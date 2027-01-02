#pragma once

#include <array>
#include <filesystem>
#include <functional>
#include <map>
#include <nlohmann/json.hpp>
#include <optional>
#include <string>

namespace WallpaperEngine::Application {
/**
 * Lets another program of the same user control the running engine through a Unix socket.
 *
 * One JSON object per line in both directions, see docs/CONTROL_SOCKET.md. Nothing here blocks: poll() does whatever
 * is pending and returns, so it can be called from the render loop.
 */
/** Changes only when clients have to change, see docs/CONTROL_SOCKET.md */
constexpr int CONTROL_PROTOCOL = 1;

/** Everything a client can ask for */
constexpr auto CONTROL_COMMANDS
    = std::to_array<const char*> ({ "status", "set-wallpaper", "set-properties", "set-display", "set-playback",
				    "pointer", "subscribe", "set-preview", "paint" });

/** What doesn't have to wait until a wallpaper is loaded */
constexpr auto CONTROL_COMMANDS_WHILE_LOADING
    = std::to_array<const char*> ({ "status", "set-playback", "pointer", "subscribe" });

/** Everything a client can be told about */
constexpr auto CONTROL_EVENTS = std::to_array<const char*> ({ "connected", "shortcut" });

class ControlSocket {
public:
    /** Handles one request. Requests without an answer (like pointer movement) return nothing */
    using Handler = std::function<std::optional<nlohmann::json> (const nlohmann::json& request)>;

    /** Longest request accepted, a client that sends more is disconnected */
    static constexpr std::size_t MAX_REQUEST_SIZE = 1024 * 1024;
    static constexpr std::size_t MAX_CLIENTS = 16;

    /**
     * Starts listening, throws std::runtime_error if that's not possible
     */
    ControlSocket (std::filesystem::path path, Handler handler);
    ~ControlSocket ();

    ControlSocket (const ControlSocket&) = delete;
    ControlSocket& operator= (const ControlSocket&) = delete;

    /**
     * Handles everything that's pending
     *
     * @param loading Only what is possible while a wallpaper is loaded. For each client the rest waits for the next
     * time
     */
    void poll (bool loading = false);

    /**
     * Sends an event to every client that asked for them with a "subscribe" request
     */
    void broadcast (const nlohmann::json& event);

    /**
     * @return A file descriptor that becomes readable when there's something to handle
     */
    [[nodiscard]] int fd () const;

private:
    struct Client {
	std::string input;
	std::string output;
	bool subscribed = false;
	/** Whether input has a request that had to wait */
	bool waiting = false;
    };

    void accept ();
    /** @return false once the client is gone */
    bool read (int client, Client& data, bool loading);
    void handleInput (Client& data, bool loading) const;
    bool write (int client, Client& data) const;
    void handleLine (const std::string& line, Client& data) const;
    void watch (int descriptor, uint32_t events, bool add) const;

    std::filesystem::path m_path;
    Handler m_handler;
    std::map<int, Client> m_clients = {};
    int m_listener = -1;
    int m_epoll = -1;
};
} // namespace WallpaperEngine::Application
