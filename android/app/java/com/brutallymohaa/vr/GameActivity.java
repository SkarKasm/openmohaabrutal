// Brutally MoHAA for Quest: the game itself (SDL runs libmain.so, OpenMoHAA).
// GPL-2.0-or-later, like OpenMoHAA.
package com.brutallymohaa.vr;

import org.libsdl.app.SDLActivity;

public class GameActivity extends SDLActivity {
	public static final String EXTRA_ARGS = "com.brutallymohaa.vr.ARGS";

	@Override
	protected String[] getLibraries() {
		return new String[] { "c++_shared", "SDL2", "GL4ES", "main" };
	}

	@Override
	protected String[] getArguments() {
		String[] args = getIntent() != null ? getIntent().getStringArrayExtra(EXTRA_ARGS) : null;
		return args != null ? args : new String[0];
	}
}
