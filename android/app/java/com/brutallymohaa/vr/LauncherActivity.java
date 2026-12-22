// Brutally MoHAA for Quest: checks that the app may read /sdcard/BrutallyMoHAA and that the
// game's files are there, says what to do if not, and otherwise starts the game.
// GPL-2.0-or-later, like OpenMoHAA.
package com.brutallymohaa.vr;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.Intent;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.os.Environment;
import android.provider.Settings;

import java.io.File;

public class LauncherActivity extends Activity {
	static final String DATA_DIR = "/sdcard/BrutallyMoHAA";

	private static boolean canRead() {
		return Build.VERSION.SDK_INT < 30 || Environment.isExternalStorageManager();
	}

	private static boolean haveGame() {
		File[] files = new File(DATA_DIR, "main").listFiles();
		if (files == null) return false;
		for (File f : files) {
			if (f.getName().toLowerCase().endsWith(".pk3")) return true;
		}
		return false;
	}

	@Override
	protected void onCreate(Bundle savedInstanceState) {
		super.onCreate(savedInstanceState);
	}

	@Override
	protected void onResume() {
		super.onResume();
		if (!canRead()) {
			new AlertDialog.Builder(this)
				.setTitle("Allow access to files")
				.setMessage("The game reads Medal of Honor's files from " + DATA_DIR
					+ ". Allow \"All files access\" on the next screen, then come back.")
				.setCancelable(false)
				.setPositiveButton("OK", (d, w) -> {
					try {
						startActivity(new Intent(Settings.ACTION_MANAGE_APP_ALL_FILES_ACCESS_PERMISSION,
							Uri.parse("package:" + getPackageName())));
					} catch (Exception e) {
						startActivity(new Intent(Settings.ACTION_MANAGE_ALL_FILES_ACCESS_PERMISSION));
					}
				})
				.show();
			return;
		}
		if (!haveGame()) {
			new File(DATA_DIR, "main").mkdirs();
			new AlertDialog.Builder(this)
				.setTitle("Game files missing")
				.setMessage("Copy the main, mainta and maintt folders from your Medal of Honor: "
					+ "Allied Assault install (GOG War Chest) into " + DATA_DIR
					+ " on the headset, then open the app again.")
				.setCancelable(false)
				.setPositiveButton("OK", (d, w) -> finishAndRemoveTask())
				.show();
			return;
		}
		startActivity(new Intent(this, GameActivity.class));
		finish();
	}
}
