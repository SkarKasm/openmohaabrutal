package org.openmoh.openmohaa;

import android.app.Activity;
import android.content.Intent;
import android.content.SharedPreferences;
import android.graphics.Color;
import android.os.Bundle;
import android.view.Gravity;
import android.widget.Button;
import android.widget.LinearLayout;
import android.widget.TextView;

import java.io.File;
import java.io.FileOutputStream;
import java.io.InputStream;
import java.io.OutputStream;

/**
 * A flat panel that picks the game before the headset view starts: Allied
 * Assault (main), Spearhead (mainta) or Breakthrough (maintt). The engine takes
 * the choice as com_target_game 0, 1 or 2, which can only be set at start up.
 * A game whose folder holds no .pk3 files is shown but can't be picked.
 */
public class GameLauncherActivity extends Activity {
    private static final String[] NAMES = { "Allied Assault", "Spearhead", "Breakthrough" };
    private static final String[] DIRS = { "main", "mainta", "maintt" };

    private File dataDir() {
        File d = getExternalFilesDir(null);
        return d != null ? d : getFilesDir();
    }

    private boolean hasPk3(String dir) {
        File[] files = new File(dataDir(), dir).listFiles();
        if (files == null) return false;
        for (File f : files) {
            if (f.getName().toLowerCase().endsWith(".pk3")) return true;
        }
        return false;
    }

    /** True when dir holds a "sound" folder (any case), where the music and ambience live outside the pk3s. */
    private boolean hasSoundDir(String dir) {
        File[] files = new File(dataDir(), dir).listFiles();
        if (files == null) return false;
        for (File f : files) {
            if (f.isDirectory() && f.getName().equalsIgnoreCase("sound")) return true;
        }
        return false;
    }

    /**
     * Copies the files the APK carries for the game's main folder (assets/main:
     * the VR settings in autoexec.cfg and the gore's pk3) into place, once for
     * each version of the app, so nothing needs copying by hand after an
     * update. A new version replaces autoexec.cfg with its own.
     */
    private void installAssets() {
        SharedPreferences p = getSharedPreferences("launcher", MODE_PRIVATE);
        long version;
        try {
            version = getPackageManager().getPackageInfo(getPackageName(), 0).getLongVersionCode();
        } catch (Exception e) {
            version = -1;
        }
        if (p.getLong("installed", 0) == version) return;
        try {
            String[] names = getAssets().list("main");
            File main = new File(dataDir(), "main");
            main.mkdirs();
            if (names != null) {
                for (String n : names) {
                    try (InputStream in = getAssets().open("main/" + n);
                         OutputStream out = new FileOutputStream(new File(main, n))) {
                        byte[] buf = new byte[65536];
                        int r;
                        while ((r = in.read(buf)) > 0) out.write(buf, 0, r);
                    }
                }
            }
            p.edit().putLong("installed", version).apply();
        } catch (Exception e) {
            android.util.Log.e("MoHBrutalAssault", "copying the app's files failed", e);
        }
    }

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        dataDir().mkdirs();
        installAssets();

        LinearLayout box = new LinearLayout(this);
        box.setOrientation(LinearLayout.VERTICAL);
        box.setGravity(Gravity.CENTER);
        box.setBackgroundColor(Color.rgb(24, 22, 18));
        box.setPadding(48, 48, 48, 48);

        TextView title = new TextView(this);
        title.setText(getApplicationInfo().loadLabel(getPackageManager()));
        title.setTextColor(Color.rgb(230, 220, 190));
        title.setTextSize(34);
        title.setGravity(Gravity.CENTER);
        title.setPadding(0, 0, 0, 36);
        box.addView(title);

        boolean haveMain = hasPk3(DIRS[0]);
        for (int i = 0; i < NAMES.length; i++) {
            final int game = i;
            Button b = new Button(this);
            // Spearhead and Breakthrough also read Allied Assault's main folder
            boolean ok = haveMain && hasPk3(DIRS[i]);
            String label = ok ? NAMES[i] : NAMES[i] + " (no files in " + DIRS[i] + ")";
            if (ok && !hasSoundDir(DIRS[0])) label += " (no main/sound folder: no music or ambience)";
            b.setText(label);
            b.setTextSize(24);
            b.setEnabled(ok);
            b.setOnClickListener(v -> start(game));
            LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT);
            lp.setMargins(0, 12, 0, 12);
            box.addView(b, lp);
        }

        TextView help = new TextView(this);
        help.setText("Game files go in " + dataDir().getAbsolutePath()
            + ": main, mainta and maintt with their .pk3 files and their sound folders, as in the PC install.");
        help.setTextColor(Color.rgb(170, 165, 150));
        help.setTextSize(16);
        help.setGravity(Gravity.CENTER);
        help.setPadding(0, 36, 0, 0);
        box.addView(help);

        setContentView(box);
    }

    private void start(int game) {
        SharedPreferences.Editor e = getSharedPreferences("launcher", MODE_PRIVATE).edit();
        e.putInt("game", game).apply();
        Intent i = new Intent(this, OpenMoHAAActivity.class);
        i.putExtra(OpenMoHAAActivity.EXTRA_ARGS, new String[] { "+set", "com_target_game", String.valueOf(game) });
        i.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
        startActivity(i);
        finish();
    }
}
