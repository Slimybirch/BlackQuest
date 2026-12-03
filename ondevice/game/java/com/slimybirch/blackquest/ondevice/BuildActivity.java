package com.slimybirch.blackquest.ondevice;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.ActivityNotFoundException;
import android.content.Intent;
import android.graphics.Typeface;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.provider.Settings;
import android.view.View;
import android.view.WindowManager;
import android.widget.Button;
import android.widget.CheckBox;
import android.widget.LinearLayout;
import android.widget.ProgressBar;
import android.widget.ScrollView;
import android.widget.TextView;

import com.slimybirch.blackquest.BlackActivity;

import java.io.File;
import java.io.IOException;
import java.io.InputStream;
import java.nio.charset.StandardCharsets;

// the launcher of the on-device build: the game built here on first launch and after an update (the compile takes
// a few minutes), the hd pack converted when asked, then BlackActivity started. Once built it starts the game after
// a short countdown, which a tap stops to rebuild or convert textures.
// adb: am start -n com.slimybirch.blackquest/.ondevice.BuildActivity -e run clean|resume [--ei jobs N] [-e hd 1]
// (-e hd 1 alone converts the textures); --ez stay true stays on this screen
public class BuildActivity extends Activity {
    private TextView access, game, hd, status, logView;
    private ProgressBar progress;
    private ScrollView scroll;
    private CheckBox withHd;
    private Button play;
    private final Handler handler = new Handler(Looper.getMainLooper());
    private String lastTail = "";
    private boolean autoStarted;   // the first build was started by itself this time
    private boolean startedHere;   // a game build started from this screen: play when it's done
    private boolean wasRunning;
    private int countdown = -1;    // seconds to the game starting by itself, -1 none
    private int jobs;

    @Override
    protected void onCreate(Bundle saved) {
        super.onCreate(saved);
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        int pad = dp(14);
        LinearLayout root = new LinearLayout(this);
        root.setOrientation(LinearLayout.VERTICAL);
        root.setPadding(pad, pad, pad, pad);

        TextView title = new TextView(this);
        title.setText("BlackQuest");
        title.setTextSize(24);
        root.addView(title);
        TextView about = new TextView(this);
        about.setText("The game is built here on the headset from your own disc: put Black.iso (or default.xbe) in "
                + "/storage/emulated/0/Black and allow file access. The first build takes a few minutes, then the game "
                + "starts. HD textures: copy the HD Reimagined pack's folder into /storage/emulated/0/Black (now or "
                + "any time later) and convert it here, then turn it on in VR SETTINGS > TEXTURES > HD PACK.");
        root.addView(about);

        access = new TextView(this);
        game = new TextView(this);
        hd = new TextView(this);
        for (TextView t : new TextView[] {access, game, hd}) {
            t.setTextSize(15);
            root.addView(t);
        }

        LinearLayout row = new LinearLayout(this);
        row.setOrientation(LinearLayout.HORIZONTAL);
        play = button("Play", v -> startGame());
        row.addView(play);
        row.addView(button("Build the game", v -> startBuild(false, withHd.isChecked())));
        row.addView(button("Rebuild from scratch", v -> startBuild(true, false)));
        row.addView(button("Convert HD textures", v -> startHd()));
        row.addView(button("Stop", v -> {
            countdown = -1;
            Job.stopRequested = true;
            Spawn.killAll();
        }));
        root.addView(row);
        LinearLayout row2 = new LinearLayout(this);
        row2.setOrientation(LinearLayout.HORIZONTAL);
        row2.addView(button("File access", v -> openAccessSettings()));
        row2.addView(button("Licenses", v -> showLicenses()));
        withHd = new CheckBox(this);
        withHd.setText("Also convert the HD textures (when the pack is there)");
        withHd.setChecked(true);
        row2.addView(withHd);
        root.addView(row2);

        status = new TextView(this);
        status.setTextSize(18);
        root.addView(status);
        progress = new ProgressBar(this, null, android.R.attr.progressBarStyleHorizontal);
        root.addView(progress, new LinearLayout.LayoutParams(LinearLayout.LayoutParams.MATCH_PARENT, dp(16)));

        scroll = new ScrollView(this);
        logView = new TextView(this);
        logView.setTypeface(Typeface.MONOSPACE);
        logView.setTextSize(11);
        logView.setTextIsSelectable(true);
        scroll.addView(logView);
        root.addView(scroll, new LinearLayout.LayoutParams(LinearLayout.LayoutParams.MATCH_PARENT, 0, 1));
        setContentView(root);
        // any touch on the screen stops the countdown to the game
        root.setOnClickListener(v -> countdown = -1);
        handleIntent(getIntent(), true);
    }

    @Override
    protected void onNewIntent(Intent intent) {
        super.onNewIntent(intent);
        setIntent(intent);
        handleIntent(intent, false);
    }

    private void handleIntent(Intent i, boolean first) {
        jobs = Math.max(0, i.getIntExtra("jobs", 0));
        String run = i.getStringExtra("run");
        boolean hdOnly = i.getStringExtra("hd") != null && run == null;
        if (run != null) startBuild(run.equals("clean"), i.getStringExtra("hd") != null);
        else if (hdOnly) startHd();
        else if (first && GameBuilder.ready(this) && !BuildService.running && !i.getBooleanExtra("stay", false))
            countdown = 4;
    }

    private Button button(String text, View.OnClickListener l) {
        Button b = new Button(this);
        b.setText(text);
        b.setAllCaps(false);
        b.setOnClickListener(v -> {
            countdown = -1;
            l.onClick(v);
        });
        return b;
    }

    private int dp(int v) {
        return Math.round(v * getResources().getDisplayMetrics().density);
    }

    private void startBuild(boolean clean, boolean alsoHd) {
        if (BuildService.running) return;
        Job.status = "Starting the build...";
        startedHere = true;
        startForegroundService(new Intent(this, BuildService.class)
                .putExtra(BuildService.EXTRA_GAME, true)
                .putExtra(BuildService.EXTRA_CLEAN, clean)
                .putExtra(BuildService.EXTRA_HD, alsoHd && HdJob.findPack(this) != null)
                .putExtra(BuildService.EXTRA_JOBS, jobs));
        BuildService.running = true;
    }

    private void startHd() {
        if (BuildService.running) return;
        Job.status = "Starting the HD conversion...";
        startedHere = false;
        startForegroundService(new Intent(this, BuildService.class).putExtra(BuildService.EXTRA_HD, true));
        BuildService.running = true;
    }

    private void startGame() {
        if (BuildService.running || !GameBuilder.ready(this)) return;
        countdown = -1;
        startActivity(new Intent(this, BlackActivity.class));
        finish();
    }

    private final Runnable poll = new Runnable() {
        int ticks;

        @Override
        public void run() {
            boolean running = BuildService.running, ready = GameBuilder.ready(BuildActivity.this);
            access.setText(Places.hasAccess() ? "File access: allowed" : "File access: NOT allowed yet (tap File access)");
            boolean built = GameBuilder.library(BuildActivity.this).isFile();
            game.setText("Game: " + (ready ? "built" : built ? "this app was updated, the game needs building again"
                    : "not built yet"));
            if (ticks % 10 == 0) hd.setText(hdText());
            play.setEnabled(ready && !running);
            // first launch (or after an update): the build starts by itself once the files can be read
            if (!ready && !running && !autoStarted && Places.hasAccess()) {
                autoStarted = true;
                startBuild(false, withHd.isChecked());
                running = true;
            }
            if (wasRunning && !running && startedHere && BuildService.gameOk && ready) countdown = 4;
            wasRunning = running;
            if (countdown >= 0 && ticks % 2 == 0) {
                if (countdown == 0) {
                    startGame();
                    return;
                }
                status.setText("Starting the game in " + countdown + " s (tap anywhere to stay here)");
                countdown--;
            } else if (countdown < 0) {
                status.setText(Job.status.isEmpty() ? (ready ? "Ready." : "") : Job.status);
            }
            progress.setMax(Math.max(1, Job.progressTotal));
            progress.setProgress(Job.progressDone);
            String t = Job.tailText();
            if (!t.equals(lastTail)) {
                lastTail = t;
                logView.setText(t + (Job.logPath.isEmpty() ? "" : "\nlog: " + Job.logPath));
                scroll.post(() -> scroll.fullScroll(View.FOCUS_DOWN));
            }
            ticks++;
            handler.postDelayed(this, 500);
        }
    };

    private String hdText() {
        File pack = Places.hasAccess() ? HdJob.findPack(this) : null;
        String[] done = HdJob.outDir(this).list((d, n) -> n.endsWith(".ktx2"));
        int n = done == null ? 0 : done.length;
        return "HD textures: " + (pack == null ? "no pack found in /storage/emulated/0/Black" : "pack found (" + pack + ")")
                + ", " + n + " converted";
    }

    @Override
    protected void onResume() {
        super.onResume();
        handler.post(poll);
    }

    @Override
    protected void onPause() {
        super.onPause();
        handler.removeCallbacks(poll);
    }

    // as BlackActivity: the app's own all files access page, else the list of all apps', else its details
    private void openAccessSettings() {
        if (Build.VERSION.SDK_INT < 30) {
            requestPermissions(new String[] {android.Manifest.permission.READ_EXTERNAL_STORAGE,
                    android.Manifest.permission.WRITE_EXTERNAL_STORAGE}, 1);
            return;
        }
        try {
            startActivity(new Intent(Settings.ACTION_MANAGE_APP_ALL_FILES_ACCESS_PERMISSION,
                    Uri.parse("package:" + getPackageName())));
        } catch (ActivityNotFoundException e) {
            try {
                startActivity(new Intent(Settings.ACTION_MANAGE_ALL_FILES_ACCESS_PERMISSION));
            } catch (ActivityNotFoundException e2) {
                startActivity(new Intent(Settings.ACTION_APPLICATION_DETAILS_SETTINGS,
                        Uri.parse("package:" + getPackageName())));
            }
        }
    }

    // the notices of what the apk carries (assets/licenses, ondevice/stage_game.py gathers them)
    private void showLicenses() {
        StringBuilder sb = new StringBuilder();
        try {
            String[] names = getAssets().list("licenses");
            if (names != null)
                for (String n : names) {
                    try (InputStream in = getAssets().open("licenses/" + n)) {
                        sb.append("==== ").append(n).append(" ====\n\n")
                                .append(new String(in.readAllBytes(), StandardCharsets.UTF_8)).append("\n\n");
                    }
                }
        } catch (IOException e) {
            sb.append(e);
        }
        TextView t = new TextView(this);
        t.setText(sb);
        t.setTextSize(11);
        t.setTextIsSelectable(true);
        t.setPadding(dp(12), dp(12), dp(12), dp(12));
        ScrollView s = new ScrollView(this);
        s.addView(t);
        new AlertDialog.Builder(this).setTitle("Licenses").setView(s).setPositiveButton("OK", null).show();
    }
}
