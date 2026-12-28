package org.openmoh.openmohaa;

import org.libsdl.app.SDLActivity;

/**
 * Entry point for the Android build.
 *
 * SDLActivity loads the libraries named below in order, then dlopen()s the last
 * one and calls SDL_main in it - which is the engine's main(), renamed by
 * SDL_main.h. libc++_shared.so, libopenal.so and libgl4es.so are pulled in
 * automatically as dependencies of libopenmohaa.so, and libgame.so /
 * libcgame.so are dlopen()ed later by the engine itself, so none of them are
 * listed here.
 *
 * GameLauncherActivity starts this with the game to play (Allied Assault,
 * Spearhead or Breakthrough) as engine arguments in EXTRA_ARGS.
 */
public class OpenMoHAAActivity extends SDLActivity {
    public static final String EXTRA_ARGS = "org.openmoh.openmohaa.ARGS";

    @Override
    protected String[] getLibraries() {
        return new String[] {
            "SDL2",
            "openmohaa",
        };
    }

    @Override
    protected String[] getArguments() {
        String[] args = getIntent() != null ? getIntent().getStringArrayExtra(EXTRA_ARGS) : null;
        return args != null ? args : new String[0];
    }
}
