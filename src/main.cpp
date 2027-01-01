#include <algorithm>
#include <csignal>
#include <cstring>
#include <iostream>

#include "WallpaperEngine/Application/ApplicationContext.h"
#include "WallpaperEngine/Application/WallpaperApplication.h"
#include "WallpaperEngine/Data/Parsers/PackageParser.h"
#include "WallpaperEngine/Logging/Log.h"
#include "WallpaperEngine/WebBrowser/BrowserFolder.h"

WallpaperEngine::Application::WallpaperApplication* app;

volatile std::sig_atomic_t stopRequested = 0;

void signalhandler (const int sig) {
    if (app == nullptr) {
	// still starting, it ends once everything can be cleaned up
	stopRequested = stopRequested || sig != SIGUSR1;
	return;
    }

    app->signal (sig);
}

void initLogging () {
    sLog.addOutput (new std::ostream (std::cout.rdbuf ()));
    sLog.addError (new std::ostream (std::cerr.rdbuf ()));
}

int main (int argc, char* argv[]) {
    try {
	// if type parameter is specified, this is a subprocess, so no logging should be enabled from our side
	bool enableLogging = true;
	const std::string typeZygote = "--type=zygote";
	const std::string typeUtility = "--type=utility";

	for (int i = 1; i < argc; i++) {
	    if (strncmp (typeZygote.c_str (), argv[i], typeZygote.size ()) == 0) {
		enableLogging = false;
		break;
	    }

	    if (strncmp (typeUtility.c_str (), argv[i], typeUtility.size ()) == 0) {
		enableLogging = false;
		break;
	    }
	}

	if (enableLogging) {
	    initLogging ();
	}

	WallpaperEngine::Application::ApplicationContext appContext (argc, argv);

	appContext.loadSettingsFromArgv ();

	if (!appContext.settings.general.pkgValidatePath.empty ()) {
	    WallpaperEngine::Data::Parsers::PackageParser::dumpPkg (appContext.settings.general.pkgValidatePath);
	    return 0;
	}

	// helpers of the browser end like other programs
	const bool isHelper = std::any_of (argv + 1, argv + argc, [] (const char* value) {
	    return strncmp (value, "--type=", 7) == 0;
	});

	if (!isHelper && !appContext.settings.general.onlyListProperties) {
	    // stop gracefully. The browser starts with the application and leaves files if it's just ended
	    std::signal (SIGINT, signalhandler);
	    std::signal (SIGTERM, signalhandler);
	    std::signal (SIGUSR1, signalhandler);

	    WallpaperEngine::WebBrowser::BrowserFolder::removeAbandoned ();
	}

	app = new WallpaperEngine::Application::WallpaperApplication (appContext);

	// halt if the list-properties option was specified
	if (appContext.settings.general.onlyListProperties) {
	    delete app;
	    return 0;
	}

	// show the wallpaper application
	if (!stopRequested) {
	    app->show ();
	}

	// remove signal handlers before destroying app
	std::signal (SIGINT, SIG_DFL);
	std::signal (SIGTERM, SIG_DFL);
	std::signal (SIGUSR1, SIG_DFL);

	delete app;

	return 0;
    } catch (const std::exception& e) {
	std::cerr << e.what () << std::endl;
	return 1;
    }
}