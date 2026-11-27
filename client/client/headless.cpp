#include "headless.h"

#include <uf/utils/io/console.h>
#include <uf/utils/window/window.h>

void client::headless::configure() {
	if ( !active() ) return;
	uf::config["window"]["refresh rate"] = 60;
	uf::config["engine"]["audio"]["mute"] = true;
	uf::config["engine"]["debug"]["loader"]["assert"] = false;
	// There is no window to have focus, and the window backends are what set this: nothing ever did, so the player's input ignored every key `key` / `mouse` injected (it only
	// reads input while the window is focused). A headless engine is always focused.
	uf::Window::focused = true;
}

void client::headless::tick() {
	if ( !ioActive() ) return;
	uf::console::pump();
}

void client::headless::terminate() {
	uf::console::terminate();
}