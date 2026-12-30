#pragma once

#include "MediaSource.h"
#include <dbus/dbus.h>

#include <vector>

namespace WallpaperEngine::Media {
class DBusMediaSource : public MediaSource {
public:
    /** @param address The bus with the players, the one of the desktop if empty */
    explicit DBusMediaSource (std::chrono::milliseconds updateInterval, const std::string& address = "");
    ~DBusMediaSource () override;

    void parseMetadata (DBusMessageIter& variant);
    void parsePlaybackStatus (DBusMessageIter& variant, const char* sender);
    void parsePosition (DBusMessageIter& variant);

    void update () override;

protected:
    void performUpdate () override;
    void initialStatusFetch ();
    void detectPlayer ();

    /** A call that is on its way. Nothing ever waits for one: this runs between two frames */
    struct Question {
	DBusPendingCall* call;
	std::chrono::steady_clock::time_point deadline;
	std::string receiver;
	std::function<void (DBusMessage*)> answered;
    };

    /**
     * Sends a call, and hands its answer to `answered` in a later update. That is never called for errors, or if the
     * answer takes too long.
     */
    void ask (DBusMessage* message, std::function<void (DBusMessage*)> answered);
    void askPlayer (
	const std::string& player, const char* property, std::function<void (DBusMessageIter& variant)> answered
    );
    void readAnswers ();

    std::vector<Question> m_questions;

    std::optional<std::string> m_currentPlayer = std::nullopt;

    DBusConnection* m_connection;
};
}