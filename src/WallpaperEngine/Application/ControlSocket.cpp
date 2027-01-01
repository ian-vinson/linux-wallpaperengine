#include "ControlSocket.h"

#include "WallpaperEngine/Logging/Log.h"

#include <algorithm>
#include <array>
#include <cerrno>
#include <cstring>
#include <stdexcept>
#include <sys/epoll.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>
#include <vector>

using namespace WallpaperEngine::Application;

namespace {
nlohmann::json failure (const std::string& code, const std::string& message) {
    return { { "ok", false }, { "code", code }, { "error", message } };
}

bool isPossibleWhileLoading (const std::string& line) {
    const auto request = nlohmann::json::parse (line, nullptr, false);

    // a mistake can be answered at any time
    return !request.is_object () || !request.contains ("cmd")
	|| std::ranges::find (CONTROL_COMMANDS_WHILE_LOADING, request["cmd"]) != CONTROL_COMMANDS_WHILE_LOADING.end ();
}
}

ControlSocket::ControlSocket (std::filesystem::path path, Handler handler) :
    m_path (std::move (path)), m_handler (std::move (handler)) {
    sockaddr_un address {};
    address.sun_family = AF_UNIX;

    if (this->m_path.string ().size () >= sizeof (address.sun_path)) {
	throw std::runtime_error ("Control socket path is too long: " + this->m_path.string ());
    }

    std::strncpy (address.sun_path, this->m_path.c_str (), sizeof (address.sun_path) - 1);

    // a socket left behind by a crash can't be bound again, anything else in that place is not ours to remove
    struct stat info {};
    if (lstat (this->m_path.c_str (), &info) == 0 && S_ISSOCK (info.st_mode)) {
	unlink (this->m_path.c_str ());
    }

    this->m_listener = socket (AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    this->m_epoll = epoll_create1 (EPOLL_CLOEXEC);

    // only this user may connect
    const mode_t previousMask = umask (0177);
    const bool ready = this->m_listener >= 0 && this->m_epoll >= 0
	&& bind (this->m_listener, reinterpret_cast<sockaddr*> (&address), sizeof (address)) == 0
	&& listen (this->m_listener, MAX_CLIENTS) == 0;
    const std::string error = std::strerror (errno);
    umask (previousMask);

    if (!ready) {
	close (this->m_listener);
	close (this->m_epoll);
	throw std::runtime_error ("Cannot open control socket " + this->m_path.string () + ": " + error);
    }

    this->watch (this->m_listener, EPOLLIN, true);
}

ControlSocket::~ControlSocket () {
    for (const auto& [client, data] : this->m_clients) {
	close (client);
    }

    close (this->m_listener);
    close (this->m_epoll);
    unlink (this->m_path.c_str ());
}

int ControlSocket::fd () const { return this->m_epoll; }

void ControlSocket::watch (const int descriptor, const uint32_t events, const bool add) const {
    epoll_event event {};
    event.events = events;
    event.data.fd = descriptor;
    epoll_ctl (this->m_epoll, add ? EPOLL_CTL_ADD : EPOLL_CTL_MOD, descriptor, &event);
}

void ControlSocket::poll (const bool loading) {
    for (auto it = this->m_clients.begin (); !loading && it != this->m_clients.end ();) {
	auto& [client, data] = *it;

	if (data.waiting) {
	    this->handleInput (data, false);

	    if (!this->write (client, data)) {
		close (client);
		it = this->m_clients.erase (it);
		continue;
	    }

	    this->watch (client, data.output.empty () ? EPOLLIN : EPOLLIN | EPOLLOUT, false);
	}

	++it;
    }

    std::array<epoll_event, MAX_CLIENTS + 1> events {};
    const int count = epoll_wait (this->m_epoll, events.data (), static_cast<int> (events.size ()), 0);

    for (int i = 0; i < count; i++) {
	const int descriptor = events[i].data.fd;

	if (descriptor == this->m_listener) {
	    this->accept ();
	    continue;
	}

	const auto it = this->m_clients.find (descriptor);

	if (it == this->m_clients.end ()) {
	    continue;
	}

	bool alive = true;

	if (events[i].events & (EPOLLIN | EPOLLHUP | EPOLLERR)) {
	    alive = this->read (descriptor, it->second, loading);
	}

	// answer whatever was asked, even if the client already stopped sending
	alive = this->write (descriptor, it->second) && alive;

	if (!alive) {
	    close (descriptor);
	    this->m_clients.erase (it);
	    continue;
	}

	this->watch (descriptor, it->second.output.empty () ? EPOLLIN : EPOLLIN | EPOLLOUT, false);
    }
}

void ControlSocket::broadcast (const nlohmann::json& event) {
    const auto line = event.dump (-1, ' ', false, nlohmann::json::error_handler_t::replace) + "\n";

    for (auto it = this->m_clients.begin (); it != this->m_clients.end ();) {
	auto& [client, data] = *it;

	if (!data.subscribed) {
	    ++it;
	    continue;
	}

	data.output += line;

	// a client that never reads must not make this grow forever
	if (!this->write (client, data) || data.output.size () > MAX_REQUEST_SIZE) {
	    close (client);
	    it = this->m_clients.erase (it);
	    continue;
	}

	this->watch (client, data.output.empty () ? EPOLLIN : EPOLLIN | EPOLLOUT, false);
	++it;
    }
}

void ControlSocket::accept () {
    while (true) {
	const int client = accept4 (this->m_listener, nullptr, nullptr, SOCK_CLOEXEC | SOCK_NONBLOCK);

	if (client < 0) {
	    return;
	}

	if (this->m_clients.size () >= MAX_CLIENTS) {
	    close (client);
	    continue;
	}

	this->m_clients.emplace (client, Client {});
	this->watch (client, EPOLLIN, true);
    }
}

bool ControlSocket::read (const int client, Client& data, const bool loading) {
    std::array<char, 4096> buffer {};
    bool alive = true;

    while (true) {
	const ssize_t received = recv (client, buffer.data (), buffer.size (), 0);

	if (received > 0) {
	    data.input.append (buffer.data (), static_cast<std::size_t> (received));

	    if (data.input.size () > MAX_REQUEST_SIZE) {
		sLog.error ("Control socket: request too long, closing the connection");
		return false;
	    }

	    continue;
	}

	if (received < 0 && errno == EINTR) {
	    continue;
	}

	alive = received < 0 && (errno == EAGAIN || errno == EWOULDBLOCK);
	break;
    }

    this->handleInput (data, loading);

    // whatever has to wait is still answered later
    return alive || data.waiting;
}

void ControlSocket::handleInput (Client& data, const bool loading) const {
    std::size_t start = 0;

    data.waiting = false;

    for (std::size_t end; (end = data.input.find ('\n', start)) != std::string::npos; start = end + 1) {
	const auto line = data.input.substr (start, end - start);

	// the answers have to stay in order, so everything after it waits as well
	if (loading && !isPossibleWhileLoading (line)) {
	    data.waiting = true;
	    break;
	}

	if (!line.empty ()) {
	    this->handleLine (line, data);
	}
    }

    data.input.erase (0, start);
}

bool ControlSocket::write (const int client, Client& data) const {
    while (!data.output.empty ()) {
	const ssize_t sent = send (client, data.output.data (), data.output.size (), MSG_NOSIGNAL);

	if (sent > 0) {
	    data.output.erase (0, static_cast<std::size_t> (sent));
	} else if (errno == EINTR) {
	    continue;
	} else {
	    return errno == EAGAIN || errno == EWOULDBLOCK;
	}
    }

    return true;
}

void ControlSocket::handleLine (const std::string& line, Client& data) const {
    std::optional<nlohmann::json> answer;
    nlohmann::json id;

    try {
	const auto request = nlohmann::json::parse (line);

	if (!request.is_object () || !request.contains ("cmd") || !request["cmd"].is_string ()) {
	    answer = failure ("bad-request", "A request is an object with a \"cmd\"");
	} else {
	    id = request.value ("id", nlohmann::json ());
	    answer = this->m_handler (request);
	    data.subscribed = data.subscribed
		|| (request["cmd"] == "subscribe" && answer.has_value () && answer->value ("ok", false));
	}
    } catch (const nlohmann::json::exception& e) {
	answer = failure ("bad-request", e.what ());
    } catch (const std::invalid_argument& e) {
	answer = failure ("bad-request", e.what ());
    } catch (const std::exception& e) {
	answer = failure ("failed", e.what ());
    }

    if (!answer.has_value ()) {
	return;
    }

    if (!id.is_null ()) {
	(*answer)["id"] = id;
    }

    // file names aren't always valid UTF-8, never let that break the answer
    data.output += answer->dump (-1, ' ', false, nlohmann::json::error_handler_t::replace) + "\n";
}
