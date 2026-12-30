#include "DBusMediaSource.h"

#include "WallpaperEngine/Data/Utils/ScopeGuard.h"
#include "WallpaperEngine/Logging/Log.h"

using namespace WallpaperEngine::Media;

namespace {
/** How long a player may think about one question, before it is asked again */
constexpr std::chrono::seconds ANSWER_TIME { 5 };

/** Reading another type as text would follow an address that isn't one */
std::string readText (DBusMessageIter& value) {
    const auto type = dbus_message_iter_get_arg_type (&value);
    const char* text = nullptr;

    if (type == DBUS_TYPE_STRING || type == DBUS_TYPE_OBJECT_PATH) {
	dbus_message_iter_get_basic (&value, &text);
    }

    return text ?: "";
}

/** Times should be signed and have 64 bits, but not every player knows */
int64_t readNumber (DBusMessageIter& value) {
    DBusBasicValue number = {};

    switch (dbus_message_iter_get_arg_type (&value)) {
	case DBUS_TYPE_INT64:
	    dbus_message_iter_get_basic (&value, &number);
	    return number.i64;
	case DBUS_TYPE_UINT64:
	    dbus_message_iter_get_basic (&value, &number);
	    return static_cast<int64_t> (number.u64);
	case DBUS_TYPE_INT32:
	    dbus_message_iter_get_basic (&value, &number);
	    return number.i32;
	case DBUS_TYPE_UINT32:
	    dbus_message_iter_get_basic (&value, &number);
	    return number.u32;
	case DBUS_TYPE_DOUBLE:
	    dbus_message_iter_get_basic (&value, &number);
	    // what doesn't fit, or isn't a number, can't be converted
	    return number.dbl > -9e18 && number.dbl < 9e18 ? static_cast<int64_t> (number.dbl) : 0;
	default:
	    return 0;
    }
}

/** Goes into the value a property was asked for */
bool openVariant (DBusMessage* reply, DBusMessageIter& variant) {
    DBusMessageIter outer;

    if (!dbus_message_iter_init (reply, &outer) || dbus_message_iter_get_arg_type (&outer) != DBUS_TYPE_VARIANT) {
	return false;
    }

    dbus_message_iter_recurse (&outer, &variant);
    return true;
}
} // namespace

DBusHandlerResult dbus_message_filter (DBusConnection* connection, DBusMessage* message, void* user_data) {
    const auto mediaSource = static_cast<DBusMediaSource*> (user_data);

    if (!dbus_message_is_signal (message, "org.freedesktop.DBus.Properties", "PropertiesChanged")) {
	return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
    }

    DBusMessageIter iter;

    // the filter gets signals of every program, whatever is in them
    if (!dbus_message_iter_init (message, &iter) || readText (iter) != "org.mpris.MediaPlayer2.Player") {
	return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
    }

    DBusMessageIter changed;

    dbus_message_iter_next (&iter);

    if (dbus_message_iter_get_arg_type (&iter) != DBUS_TYPE_ARRAY) {
	return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
    }

    dbus_message_iter_recurse (&iter, &changed);

    while (dbus_message_iter_get_arg_type (&changed) == DBUS_TYPE_DICT_ENTRY) {
	DBusMessageIter entry;
	dbus_message_iter_recurse (&changed, &entry);

	const std::string keyStr = readText (entry);
	dbus_message_iter_next (&entry);

	if (dbus_message_iter_get_arg_type (&entry) != DBUS_TYPE_VARIANT) {
	    dbus_message_iter_next (&changed);
	    continue;
	}

	DBusMessageIter value;
	dbus_message_iter_recurse (&entry, &value);

	if (keyStr == "Metadata") {
	    mediaSource->parseMetadata (value);
	} else if (keyStr == "PlaybackStatus") {
	    mediaSource->parsePlaybackStatus (value, dbus_message_get_sender (message));
	}

	dbus_message_iter_next (&changed);
    }

    return DBUS_HANDLER_RESULT_HANDLED;
}

DBusMediaSource::DBusMediaSource (std::chrono::milliseconds updateInterval, const std::string& address) :
    MediaSource (updateInterval) {
    DBusError err;

    dbus_error_init (&err);

    // a connection of its own: the library keeps the shared one, and its address, for the whole program
    this->m_connection = address.empty () ? dbus_bus_get_private (DBUS_BUS_SESSION, &err)
					  : dbus_connection_open_private (address.c_str (), &err);

    if (!this->m_connection) {
	sLog.exception ("Could not connect to DBus: ", err.message);
    }

    if (!address.empty () && !dbus_bus_register (this->m_connection, nullptr)) {
	dbus_connection_close (this->m_connection);
	dbus_connection_unref (this->m_connection);
	sLog.exception ("Could not register at the bus ", address);
    }

    dbus_connection_add_filter (this->m_connection, dbus_message_filter, this, nullptr);

    dbus_bus_add_match (
	this->m_connection, "type='signal',interface='org.freedesktop.DBus.Properties',member='PropertiesChanged'",
	nullptr
    );

    dbus_connection_flush (this->m_connection);

    this->detectPlayer ();
}

DBusMediaSource::~DBusMediaSource () {
    for (const auto& question : this->m_questions) {
	dbus_pending_call_cancel (question.call);
	dbus_pending_call_unref (question.call);
    }

    dbus_connection_remove_filter (this->m_connection, dbus_message_filter, this);

    dbus_connection_close (this->m_connection);
    dbus_connection_unref (this->m_connection);
}

void DBusMediaSource::parseMetadata (DBusMessageIter& variant) {
    DBusMessageIter dict;

    // players don't always answer with what the standard says
    if (dbus_message_iter_get_arg_type (&variant) != DBUS_TYPE_ARRAY) {
	return;
    }

    dbus_message_iter_recurse (&variant, &dict);

    bool metadataUpdate = false;
    bool albumUpdate = false;

    while (dbus_message_iter_get_arg_type (&dict) == DBUS_TYPE_DICT_ENTRY) {
	DBusMessageIter entry;
	dbus_message_iter_recurse (&dict, &entry);

	const std::string keyStr = readText (entry);
	dbus_message_iter_next (&entry);

	if (dbus_message_iter_get_arg_type (&entry) != DBUS_TYPE_VARIANT) {
	    dbus_message_iter_next (&dict);
	    continue;
	}

	DBusMessageIter value;
	dbus_message_iter_recurse (&entry, &value);

	if (keyStr == "xesam:title") {
	    const std::string titleStr = readText (value);

	    if (this->m_mediaInfo.title != titleStr) {
		this->m_mediaInfo.title = titleStr;
		metadataUpdate = true;
	    }
	} else if (keyStr == "xesam:artist") {
	    DBusMessageIter arr = value;

	    if (dbus_message_iter_get_arg_type (&value) == DBUS_TYPE_ARRAY) {
		dbus_message_iter_recurse (&value, &arr);
	    }

	    if (dbus_message_iter_get_arg_type (&arr) == DBUS_TYPE_STRING) {
		const std::string artistStr = readText (arr);

		if (this->m_mediaInfo.artist != artistStr) {
		    this->m_mediaInfo.artist = artistStr;
		    metadataUpdate = true;
		}
	    }
	} else if (keyStr == "xesam:album") {
	    const std::string albumStr = readText (value);

	    if (this->m_mediaInfo.album != albumStr) {
		this->m_mediaInfo.album = albumStr;
		albumUpdate = true;
	    }
	} else if (keyStr == "xesam:albumArtist" || keyStr == "xesam:genre") {
	    std::string& target
		= keyStr == "xesam:genre" ? this->m_mediaInfo.genres : this->m_mediaInfo.albumArtist;
	    std::string names;
	    DBusMessageIter arr;

	    if (dbus_message_iter_get_arg_type (&value) == DBUS_TYPE_ARRAY) {
		dbus_message_iter_recurse (&value, &arr);
		while (dbus_message_iter_get_arg_type (&arr) == DBUS_TYPE_STRING) {
		    const char* name = nullptr;
		    dbus_message_iter_get_basic (&arr, &name);
		    names += (names.empty () ? "" : ", ") + std::string (name ?: "");
		    dbus_message_iter_next (&arr);
		}
	    }

	    if (target != names) {
		target = names;
		metadataUpdate = true;
	    }
	} else if (keyStr == "mpris:artUrl") {
	    const std::string artUrlStr = readText (value);

	    if (artUrlStr.empty () && this->m_mediaInfo.url.has_value ()) {
		this->m_mediaInfo.url.reset ();
		albumUpdate = true;
	    } else if (this->m_mediaInfo.url.has_value () && artUrlStr != *this->m_mediaInfo.url) {
		this->m_mediaInfo.url = artUrlStr;
		albumUpdate = true;
	    } else if (!this->m_mediaInfo.url.has_value ()) {
		this->m_mediaInfo.url = artUrlStr;
		albumUpdate = true;
	    }
	} else if (keyStr == "mpris:length") {
	    const int64_t length = readNumber (value);

	    if (this->m_mediaInfo.duration != length) {
		this->m_mediaInfo.duration = length;
		metadataUpdate = true;
	    }
	}

	dbus_message_iter_next (&dict);
    }

    sLog.debug (
	"Player metadata received: title=", this->m_mediaInfo.title, ",artist=", this->m_mediaInfo.artist,
	",album=", this->m_mediaInfo.album, ",url=", this->m_mediaInfo.url.has_value () ? *this->m_mediaInfo.url : ""
    );

    if (metadataUpdate) {
	this->fireMetadataListeners ();
    }

    if (albumUpdate) {
	this->fireAlbumArtListeners ();
    }
}

void DBusMediaSource::parsePlaybackStatus (DBusMessageIter& variant, const char* sender) {
    const std::string statusStr = readText (variant);
    PlaybackState newState = this->m_mediaInfo.playbackState;

    if (statusStr == "Playing") {
	if (sender != nullptr) {
	    this->m_currentPlayer = sender;
	}

	newState = PlaybackState::Playing;
    } else if (statusStr == "Paused") {
	newState = PlaybackState::Paused;
    } else {
	newState = PlaybackState::Stopped;
    }

    if (newState != this->m_mediaInfo.playbackState) {
	this->m_mediaInfo.playbackState = newState;
	this->fireMetadataListeners ();
    }
}

void DBusMediaSource::parsePosition (DBusMessageIter& variant) {
    const int64_t position = readNumber (variant);

    if (this->m_mediaInfo.position != position) {
	this->m_mediaInfo.position = position;
	this->fireMetadataListeners ();
    }
}

void DBusMediaSource::update () {
    this->MediaSource::update ();

    // drain any dbus events
    dbus_connection_read_write (this->m_connection, 0);

    while (dbus_connection_dispatch (this->m_connection) == DBUS_DISPATCH_DATA_REMAINS)
	;

    this->readAnswers ();
}

void DBusMediaSource::ask (DBusMessage* message, std::function<void (DBusMessage*)> answered) {
    Data::Utils::ScopeGuard guard ([message] { dbus_message_unref (message); });
    DBusPendingCall* call = nullptr;

    if (!dbus_connection_send_with_reply (this->m_connection, message, &call, DBUS_TIMEOUT_INFINITE) || !call) {
	return;
    }

    this->m_questions.push_back (
	{ .call = call,
	  .deadline = std::chrono::steady_clock::now () + ANSWER_TIME,
	  .receiver = dbus_message_get_destination (message),
	  .answered = std::move (answered) }
    );
}

void DBusMediaSource::askPlayer (
    const std::string& player, const char* property, std::function<void (DBusMessageIter& variant)> answered
) {
    const char* interface = "org.mpris.MediaPlayer2.Player";
    DBusMessage* message = dbus_message_new_method_call (
	player.c_str (), "/org/mpris/MediaPlayer2", "org.freedesktop.DBus.Properties", "Get"
    );

    // a player that was closed must stay closed
    dbus_message_set_auto_start (message, FALSE);
    dbus_message_append_args (message, DBUS_TYPE_STRING, &interface, DBUS_TYPE_STRING, &property, DBUS_TYPE_INVALID);

    this->ask (message, [answered = std::move (answered)] (DBusMessage* reply) {
	DBusMessageIter variant;

	if (openVariant (reply, variant)) {
	    answered (variant);
	}
    });
}

void DBusMediaSource::readAnswers () {
    const auto now = std::chrono::steady_clock::now ();
    // answers can lead to new questions
    std::vector<Question> questions;
    std::swap (questions, this->m_questions);

    for (auto& question : questions) {
	const bool completed = dbus_pending_call_get_completed (question.call);

	if (!completed && now < question.deadline) {
	    this->m_questions.push_back (std::move (question));
	    continue;
	}

	if (!completed) {
	    sLog.debug ("No answer from ", question.receiver);
	    dbus_pending_call_cancel (question.call);
	} else if (DBusMessage* reply = dbus_pending_call_steal_reply (question.call); reply != nullptr) {
	    if (dbus_message_get_type (reply) == DBUS_MESSAGE_TYPE_METHOD_RETURN) {
		question.answered (reply);
	    } else {
		sLog.debug ("DBus error from ", question.receiver, ": ", dbus_message_get_error_name (reply) ?: "");
	    }

	    dbus_message_unref (reply);
	}

	dbus_pending_call_unref (question.call);
    }
}

void DBusMediaSource::detectPlayer () {
    DBusMessage* message = dbus_message_new_method_call (
	"org.freedesktop.DBus", "/org/freedesktop/DBus", "org.freedesktop.DBus", "ListNames"
    );

    this->ask (message, [this] (DBusMessage* reply) {
	DBusMessageIter iter;
	DBusMessageIter array;

	if (!dbus_message_iter_init (reply, &iter) || dbus_message_iter_get_arg_type (&iter) != DBUS_TYPE_ARRAY) {
	    return;
	}

	dbus_message_iter_recurse (&iter, &array);

	for (; dbus_message_iter_get_arg_type (&array) != DBUS_TYPE_INVALID; dbus_message_iter_next (&array)) {
	    const std::string player = readText (array);

	    if (!player.starts_with ("org.mpris.MediaPlayer2.")) {
		continue;
	    }

	    // all at once, so one that doesn't answer isn't in the way of the others
	    this->askPlayer (player, "PlaybackStatus", [this, player] (DBusMessageIter& variant) {
		if (this->m_currentPlayer.has_value ()) {
		    return;
		}

		this->parsePlaybackStatus (variant, player.c_str ());
		this->initialStatusFetch ();
	    });
	}
    });
}

void DBusMediaSource::initialStatusFetch () {
    if (!this->m_currentPlayer.has_value ()) {
	return;
    }

    this->askPlayer (*this->m_currentPlayer, "Metadata", [this, player = *this->m_currentPlayer] (auto& variant) {
	if (this->m_currentPlayer == player) {
	    this->parseMetadata (variant);
	}
    });
}

void DBusMediaSource::performUpdate () {
    // nothing to do if no player is detected
    if (!this->m_currentPlayer.has_value ()) {
	return;
    }

    // still busy with the last question
    for (const auto& question : this->m_questions) {
	if (question.receiver == *this->m_currentPlayer) {
	    return;
	}
    }

    this->askPlayer (*this->m_currentPlayer, "Position", [this, player = *this->m_currentPlayer] (auto& variant) {
	if (this->m_currentPlayer == player) {
	    this->parsePosition (variant);
	}
    });
}
