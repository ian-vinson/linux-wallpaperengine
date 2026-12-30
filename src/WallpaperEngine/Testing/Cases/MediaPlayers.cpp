#include <catch2/catch_test_macros.hpp>

#include "WallpaperEngine/Media/DBusMediaSource.h"

#include <algorithm>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>
#include <thread>

using WallpaperEngine::Media::DBusMediaSource;
using namespace std::chrono_literals;
using Clock = std::chrono::steady_clock;

namespace {
/** A bus of our own, so real players neither disturb the test nor notice it */
class Bus {
public:
    Bus () {
	FILE* output = popen ("dbus-daemon --session --fork --print-address=1 --print-pid=1 2>/dev/null", "r");
	char line[512];

	if (output == nullptr) {
	    return;
	}

	if (fgets (line, sizeof (line), output) != nullptr) {
	    this->address = line;
	    this->address.erase (this->address.find_last_not_of ('\n') + 1);
	}

	if (fgets (line, sizeof (line), output) != nullptr) {
	    this->pid = atoi (line);
	}

	pclose (output);
    }

    ~Bus () {
	if (this->pid > 0) {
	    kill (this->pid, SIGTERM);
	}
    }

    std::string address;
    pid_t pid = 0;
};

/** Has a name on the bus, and only answers when told to */
class Player {
public:
    Player (const Bus& bus, const char* name) {
	this->m_connection = dbus_connection_open_private (bus.address.c_str (), nullptr);
	REQUIRE (this->m_connection != nullptr);
	dbus_connection_set_exit_on_disconnect (this->m_connection, FALSE);
	REQUIRE (dbus_bus_register (this->m_connection, nullptr));
	REQUIRE (dbus_bus_request_name (this->m_connection, name, 0, nullptr) == DBUS_REQUEST_NAME_REPLY_PRIMARY_OWNER);
    }

    ~Player () {
	dbus_connection_close (this->m_connection);
	dbus_connection_unref (this->m_connection);
    }

    void answer () {
	dbus_connection_read_write (this->m_connection, 0);

	while (DBusMessage* message = dbus_connection_pop_message (this->m_connection)) {
	    const char* interface = nullptr;
	    const char* property = nullptr;

	    if (dbus_message_is_method_call (message, "org.freedesktop.DBus.Properties", "Get")
		&& dbus_message_get_args (
		    message, nullptr, DBUS_TYPE_STRING, &interface, DBUS_TYPE_STRING, &property, DBUS_TYPE_INVALID
		)) {
		this->reply (message, property);
	    }

	    dbus_message_unref (message);
	}
    }

private:
    void reply (DBusMessage* question, const std::string& property) {
	DBusMessage* message = dbus_message_new_method_return (question);
	DBusMessageIter outer, variant, dict, entry, value;
	const char* playing = "Playing";
	const char* key = "xesam:title";
	const char* title = "Song";
	const dbus_int64_t position = 42;

	dbus_message_iter_init_append (message, &outer);

	if (property == "Position") {
	    dbus_message_iter_open_container (&outer, DBUS_TYPE_VARIANT, "x", &variant);
	    dbus_message_iter_append_basic (&variant, DBUS_TYPE_INT64, &position);
	} else if (property == "PlaybackStatus") {
	    dbus_message_iter_open_container (&outer, DBUS_TYPE_VARIANT, "s", &variant);
	    dbus_message_iter_append_basic (&variant, DBUS_TYPE_STRING, &playing);
	} else {
	    dbus_message_iter_open_container (&outer, DBUS_TYPE_VARIANT, "a{sv}", &variant);
	    dbus_message_iter_open_container (&variant, DBUS_TYPE_ARRAY, "{sv}", &dict);
	    dbus_message_iter_open_container (&dict, DBUS_TYPE_DICT_ENTRY, nullptr, &entry);
	    dbus_message_iter_append_basic (&entry, DBUS_TYPE_STRING, &key);
	    dbus_message_iter_open_container (&entry, DBUS_TYPE_VARIANT, "s", &value);
	    dbus_message_iter_append_basic (&value, DBUS_TYPE_STRING, &title);
	    dbus_message_iter_close_container (&entry, &value);
	    dbus_message_iter_close_container (&dict, &entry);
	    dbus_message_iter_close_container (&variant, &dict);
	}

	dbus_message_iter_close_container (&outer, &variant);
	dbus_connection_send (this->m_connection, message, nullptr);
	dbus_connection_flush (this->m_connection);
	dbus_message_unref (message);
    }

    DBusConnection* m_connection;
};
}

TEST_CASE ("Music players that stop responding don't hold up the picture", "[media]") {
    const Bus bus;

    if (bus.pid == 0) {
	SKIP ("dbus-daemon can't be started");
    }

    const char* before = getenv ("DBUS_SESSION_BUS_ADDRESS");
    const std::string address = before ?: "";
    setenv ("DBUS_SESSION_BUS_ADDRESS", bus.address.c_str (), 1);

    // the bus lists names in no useful order, so there is a silent one on both sides
    Player silent (bus, "org.mpris.MediaPlayer2.aaa");
    Player player (bus, "org.mpris.MediaPlayer2.mmm");
    Player silentToo (bus, "org.mpris.MediaPlayer2.zzz");

    auto longest = Clock::duration::zero ();
    const auto timed = [&longest] (const auto& action) {
	const auto start = Clock::now ();
	action ();
	longest = std::max (longest, Clock::now () - start);
    };

    std::unique_ptr<DBusMediaSource> source;
    timed ([&] { source = std::make_unique<DBusMediaSource> (20ms); });
    address.empty () ? unsetenv ("DBUS_SESSION_BUS_ADDRESS")
		     : setenv ("DBUS_SESSION_BUS_ADDRESS", address.c_str (), 1);

    const auto run = [&] (std::chrono::milliseconds time, bool answers, const auto& done) {
	for (const auto end = Clock::now () + time; Clock::now () < end && !done ();) {
	    if (answers) {
		player.answer ();
	    }

	    timed ([&] { source->update (); });
	    std::this_thread::sleep_for (2ms);
	}

	return done ();
    };
    const auto& info = source->getMediaInfo ();

    // the one that answers is found and read
    CHECK (run (3s, true, [&] { return info.title == "Song" && info.position == 42; }));
    CHECK (info.playbackState == DBusMediaSource::Playing);

    // then it hangs as well, for longer than an answer may take
    run (5500ms, false, [] { return false; });
    CHECK (info.title == "Song");

    // generous for busy computers, a wait would be seconds
    CHECK (longest < 250ms);

    source.reset ();
}
