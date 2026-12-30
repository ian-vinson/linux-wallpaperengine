#include "DBusMediaSource.h"

#include "WallpaperEngine/Data/Utils/ScopeGuard.h"
#include "WallpaperEngine/Logging/Log.h"

using namespace WallpaperEngine::Media;

namespace {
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

DBusMediaSource::DBusMediaSource (std::chrono::milliseconds updateInterval) : MediaSource (updateInterval) {
    DBusError err;

    dbus_error_init (&err);

    this->m_connection = dbus_bus_get (DBUS_BUS_SESSION, &err);

    if (!this->m_connection) {
	sLog.exception ("Could not connect to DBus: ", err.message);
    }

    dbus_connection_add_filter (this->m_connection, dbus_message_filter, this, nullptr);

    dbus_bus_add_match (
	this->m_connection, "type='signal',interface='org.freedesktop.DBus.Properties',member='PropertiesChanged'",
	nullptr
    );

    dbus_connection_flush (this->m_connection);

    this->detectPlayer ();
    this->initialStatusFetch ();
}

DBusMediaSource::~DBusMediaSource () {
    dbus_connection_remove_filter (this->m_connection, dbus_message_filter, this);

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
}

DBusMessage* DBusMediaSource::dbusMessage (
    const char* bus_name, const char* path, const char* interface, const char* method, const char* iface,
    const char* prop
) {
    DBusError err;
    dbus_error_init (&err);

    DBusMessage* msg = dbus_message_new_method_call (bus_name, path, interface, method);
    Data::Utils::ScopeGuard guard ([msg] { dbus_message_unref (msg); });

    if (iface != nullptr && prop != nullptr) {
	dbus_message_append_args (msg, DBUS_TYPE_STRING, &iface, DBUS_TYPE_STRING, &prop, DBUS_TYPE_INVALID);
    }

    DBusMessage* reply = dbus_connection_send_with_reply_and_block (m_connection, msg, -1, &err);

    if (reply == nullptr) {
	sLog.error ("DBus error: ", err.message, " (", err.name, ")");
	return nullptr;
    }

    return reply;
}

void DBusMediaSource::detectPlayer () {
    DBusMessage* reply
	= this->dbusMessage ("org.freedesktop.DBus", "/org/freedesktop/DBus", "org.freedesktop.DBus", "ListNames");

    if (reply == nullptr) {
	return;
    }

    Data::Utils::ScopeGuard guard ([reply] { dbus_message_unref (reply); });
    std::vector<std::string> players;
    DBusMessageIter iter;
    dbus_message_iter_init (reply, &iter);

    if (dbus_message_iter_get_arg_type (&iter) != DBUS_TYPE_ARRAY) {
	return;
    }

    DBusMessageIter array;
    dbus_message_iter_recurse (&iter, &array);

    while (dbus_message_iter_get_arg_type (&array) != DBUS_TYPE_INVALID) {
	char* name;
	dbus_message_iter_get_basic (&array, &name);

	std::string service = name;

	if (service.starts_with ("org.mpris.MediaPlayer2.")) {
	    players.push_back (service);
	}

	dbus_message_iter_next (&array);
    }

    if (players.empty ()) {
	return;
    }

    for (const auto& player : players) {
	// also get playback status
	reply = this->dbusMessage (
	    player.c_str (), "/org/mpris/MediaPlayer2", "org.freedesktop.DBus.Properties", "Get",
	    "org.mpris.MediaPlayer2.Player", "PlaybackStatus"
	);

	if (reply == nullptr) {
	    continue;
	}

	Data::Utils::ScopeGuard guard2 ([reply] { dbus_message_unref (reply); });

	DBusMessageIter variant;

	if (!openVariant (reply, variant)) {
	    continue;
	}

	this->parsePlaybackStatus (variant, player.c_str ());

	if (this->m_currentPlayer.has_value ()) {
	    break;
	}
    }
}

void DBusMediaSource::initialStatusFetch () {
    if (this->m_currentPlayer.has_value () == false) {
	return;
    }

    DBusMessage* reply = this->dbusMessage (
	this->m_currentPlayer.value ().c_str (), "/org/mpris/MediaPlayer2", "org.freedesktop.DBus.Properties", "Get",
	"org.mpris.MediaPlayer2.Player", "Metadata"
    );

    if (reply == nullptr) {
	return;
    }

    Data::Utils::ScopeGuard guard ([reply] { dbus_message_unref (reply); });
    DBusMessageIter variant;

    if (!openVariant (reply, variant)) {
	return;
    }

    this->parseMetadata (variant);
}

void DBusMediaSource::performUpdate () {
    // nothing to do if no player is detected
    if (!this->m_currentPlayer.has_value ()) {
	return;
    }

    DBusMessage* reply = this->dbusMessage (
	this->m_currentPlayer.value ().c_str (), "/org/mpris/MediaPlayer2", "org.freedesktop.DBus.Properties", "Get",
	"org.mpris.MediaPlayer2.Player", "Position"
    );

    if (reply == nullptr) {
	return;
    }

    Data::Utils::ScopeGuard guard ([reply] { dbus_message_unref (reply); });
    DBusMessageIter variant;

    if (!openVariant (reply, variant)) {
	return;
    }

    const int64_t position = readNumber (variant);

    if (this->m_mediaInfo.position != position) {
	this->m_mediaInfo.position = position;
	this->fireMetadataListeners ();
    }
}