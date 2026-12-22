// Brutally MoHAA for Quest: the Android entry point. GPL-2.0-or-later, like OpenMoHAA.
// Adapted from cricastrocoli/openmohaa-android native/android_glue.c (GPL-2.0).
//
// What the engine's Android changes expect from the app: the entry point (main_android),
// where the native libraries are (nativeLibsPath) and the screen size.
//
// Files: /sdcard/BrutallyMoHAA holds the game as on the PC (main/, mainta/, maintt/ with
// their .pk3 files); settings and saves go in /sdcard/BrutallyMoHAA/home.

#include <dlfcn.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include <android/log.h>
#include "SDL.h"
#include "SDL_main.h"

#define LOG(...) __android_log_print(ANDROID_LOG_INFO, "BrutallyMoHAA", __VA_ARGS__)

#define OMH_DATA_DIR "/sdcard/BrutallyMoHAA"

int main_android(int argc, char** argv);

// Read by Sys_LoadDll: the game modules (libmohaa_game_dev.so, libmohaa_cgame_dev.so) sit
// next to libmain.so, in the app's native library folder.
const char* nativeLibsPath = "";

// Read by RB_SwapBuffers: the whole screen, in pixels.
int mobile_screen_width = 1920;
int mobile_screen_height = 1080;

static void findNativeLibsPath(void) {
  static char dir[PATH_MAX];
  Dl_info info;
  if(dladdr((void*) findNativeLibsPath, &info) && info.dli_fname) {
    snprintf(dir, sizeof(dir), "%s", info.dli_fname);
    char* slash = strrchr(dir, '/');
    if(slash) *slash = 0;
    nativeLibsPath = dir;
  }
}

int SDL_main(int argc, char** argv) {
  findNativeLibsPath();
  // Android's Back button reaches the game (as Esc, the menu) instead of closing the app.
  SDL_SetHint(SDL_HINT_ANDROID_TRAP_BACK_BUTTON, "1");

  SDL_DisplayMode mode;
  if(SDL_GetDesktopDisplayMode(0, &mode) == 0) {
    mobile_screen_width = mode.w > mode.h ? mode.w : mode.h;
    mobile_screen_height = mode.w > mode.h ? mode.h : mode.w;
  }

  static char homePath[PATH_MAX];
  snprintf(homePath, sizeof(homePath), "%s/home", OMH_DATA_DIR);
  mkdir(OMH_DATA_DIR, 0755);
  mkdir(homePath, 0755);
  setenv("HOME", homePath, 1);
  // gl4es: translate to OpenGL ES 2 (the engine asks SDL for an ES 2 context).
  setenv("LIBGL_ES", "2", 1);
  LOG("libs %s, game %s, home %s, screen %dx%d", nativeLibsPath, OMH_DATA_DIR, homePath,
      mobile_screen_width, mobile_screen_height);

  // Our defaults first; arguments from the activity come after, so they win.
  static char* args[256];
  int count = 0;
  char* defaults[] = {
    "openmohaa",
    "+set", "fs_basepath", OMH_DATA_DIR,
    "+set", "fs_homepath", homePath,
    "+set", "r_fullscreen", "1",
    "+set", "r_mode", "-2",
  };
  for(size_t i = 0; i < sizeof(defaults) / sizeof(defaults[0]); i++) args[count++] = defaults[i];
  for(int i = 1; i < argc && count < (int) (sizeof(args) / sizeof(args[0])) - 1; i++) {
    args[count++] = argv[i];
    LOG("arg %s", argv[i]);
  }
  args[count] = NULL;
  return main_android(count, args);
}
