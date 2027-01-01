#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <poll.h>
#include <string>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>
#include <vector>

#include "WallpaperEngine/Application/ControlSocket.h"

using nlohmann::json;
using WallpaperEngine::Application::ControlSocket;

namespace {
std::filesystem::path testPath () {
    return std::filesystem::temp_directory_path () / ("lwe-control-test-" + std::to_string (getpid ()));
}

int connectTo (const std::filesystem::path& path) {
    const int fd = socket (AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    sockaddr_un address {};
    address.sun_family = AF_UNIX;
    path.string ().copy (address.sun_path, sizeof (address.sun_path) - 1);
    REQUIRE (connect (fd, reinterpret_cast<sockaddr*> (&address), sizeof (address)) == 0);
    return fd;
}

void sendTo (const int fd, const std::string& data) {
    REQUIRE (send (fd, data.data (), data.size (), MSG_NOSIGNAL) == static_cast<ssize_t> (data.size ()));
}

std::string receive (const int fd) {
    char buffer[4096];
    const ssize_t size = recv (fd, buffer, sizeof (buffer), 0);
    return size > 0 ? std::string (buffer, size) : "";
}

std::optional<json> echo (const json& request) {
    if (request["cmd"] == "quiet") {
	return std::nullopt;
    }
    if (request["cmd"] == "throw") {
	throw std::runtime_error ("broken");
    }
    if (request["cmd"] == "mistake") {
	throw std::invalid_argument ("what was asked for makes no sense");
    }
    return json { { "ok", true }, { "got", request["cmd"] } };
}
}

TEST_CASE ("Control socket answers one line per request, in order") {
    ControlSocket control (testPath (), echo);
    const int client = connectTo (testPath ());

    sendTo (client, "{\"cmd\":\"a\",\"id\":7}\n{\"cmd\":\"quiet\"}\n{\"cmd\":\"b\"}\n{\"cmd\":");
    control.poll (); // the connection
    control.poll (); // the requests

    const auto answer = receive (client);
    const auto split = answer.find ('\n');
    CHECK (json::parse (answer.substr (0, split)) == json { { "ok", true }, { "got", "a" }, { "id", 7 } });
    CHECK (json::parse (answer.substr (split + 1)) == json { { "ok", true }, { "got", "b" } });

    // the last request was only half there
    sendTo (client, "\"c\"}\n");
    control.poll ();
    CHECK (json::parse (receive (client))["got"] == "c");

    close (client);
}

TEST_CASE ("Control socket sends events only to clients that asked for them") {
    ControlSocket control (testPath (), echo);
    const int listening = connectTo (testPath ());
    const int other = connectTo (testPath ());
    sendTo (listening, "{\"cmd\":\"subscribe\"}\n");
    control.poll ();
    control.poll ();
    CHECK (json::parse (receive (listening))["got"] == "subscribe");

    control.broadcast ({ { "event", "a" } });
    CHECK (json::parse (receive (listening))["event"] == "a");
    CHECK (receive (other).empty ());

    // someone leaving doesn't keep the others from getting theirs
    close (listening);
    control.broadcast ({ { "event", "b" } });
    control.broadcast ({ { "event", "c" } });
    sendTo (other, "{\"cmd\":\"still here\"}\n");
    control.poll ();
    CHECK (json::parse (receive (other))["ok"] == true);

    close (other);
}

TEST_CASE ("Control socket survives bad requests") {
    ControlSocket control (testPath (), echo);
    const int client = connectTo (testPath ());
    control.poll ();

    for (const std::string request : { "not json", "[]", "{}", "{\"cmd\":1}" }) {
	sendTo (client, request + "\n");
	control.poll ();
	CHECK (json::parse (receive (client))["code"] == "bad-request");
    }

    sendTo (client, "{\"cmd\":\"throw\"}\n");
    control.poll ();
    CHECK (json::parse (receive (client))["code"] == "failed");

    sendTo (client, "{\"cmd\":\"mistake\"}\n");
    control.poll ();
    CHECK (json::parse (receive (client))["code"] == "bad-request");

    sendTo (client, "{\"cmd\":\"still here\"}\n");
    control.poll ();
    CHECK (json::parse (receive (client))["ok"] == true);

    close (client);
}

TEST_CASE ("Control socket answers a client that already stopped sending") {
    ControlSocket control (testPath (), echo);
    const int client = connectTo (testPath ());
    sendTo (client, "{\"cmd\":\"a\"}\n");
    shutdown (client, SHUT_WR);
    control.poll ();
    control.poll ();
    CHECK (json::parse (receive (client))["got"] == "a");
    close (client);
}

TEST_CASE ("Control socket wakes a poll only when there is something to do") {
    ControlSocket control (testPath (), echo);
    pollfd descriptor = { .fd = control.fd (), .events = POLLIN, .revents = 0 };
    CHECK (poll (&descriptor, 1, 0) == 0);

    const int client = connectTo (testPath ());
    CHECK (poll (&descriptor, 1, 100) == 1);
    control.poll ();
    CHECK (poll (&descriptor, 1, 0) == 0);

    close (client);
    CHECK (poll (&descriptor, 1, 100) == 1);
    control.poll ();
    CHECK (poll (&descriptor, 1, 0) == 0);
}

TEST_CASE ("Control socket keeps what has to wait while a wallpaper is loaded") {
    std::vector<std::string> handled;
    ControlSocket control (testPath (), [&handled] (const json& request) {
	handled.push_back (request["cmd"]);
	return echo (request);
    });
    const int client = connectTo (testPath ());
    const int other = connectTo (testPath ());

    sendTo (client, "{\"cmd\":\"status\"}\n{\"cmd\":\"set-wallpaper\"}\n{\"cmd\":\"status\"}\n");
    control.poll (true); // the connections
    control.poll (true);
    CHECK (handled == std::vector<std::string> { "status" });
    CHECK (json::parse (receive (client))["got"] == "status");

    // other clients don't wait for that one
    sendTo (other, "{\"cmd\":\"set-playback\"}\n");
    control.poll (true);
    CHECK (handled == std::vector<std::string> { "status", "set-playback" });

    // nothing new arrives, but there's still something to do
    control.poll ();
    CHECK (handled == std::vector<std::string> { "status", "set-playback", "set-wallpaper", "status" });
    const auto answer = receive (client);
    CHECK (json::parse (answer.substr (0, answer.find ('\n')))["got"] == "set-wallpaper");

    close (client);
    close (other);
}

TEST_CASE ("Control socket is private, replaces a leftover and cleans up") {
    {
	// what a crash leaves behind
	const int leftover = socket (AF_UNIX, SOCK_STREAM, 0);
	sockaddr_un address {};
	address.sun_family = AF_UNIX;
	testPath ().string ().copy (address.sun_path, sizeof (address.sun_path) - 1);
	REQUIRE (bind (leftover, reinterpret_cast<sockaddr*> (&address), sizeof (address)) == 0);
	close (leftover);

	ControlSocket control (testPath (), echo);
	struct stat info {};
	REQUIRE (stat (testPath ().c_str (), &info) == 0);
	CHECK ((info.st_mode & 0777) == 0600);
    }
    CHECK_FALSE (std::filesystem::exists (testPath ()));
}
