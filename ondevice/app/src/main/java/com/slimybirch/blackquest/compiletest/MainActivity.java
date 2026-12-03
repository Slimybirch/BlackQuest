package com.slimybirch.blackquest.compiletest;

import android.app.Activity;
import android.content.ActivityNotFoundException;
import android.content.Intent;
import android.graphics.Typeface;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.os.Environment;
import android.os.Handler;
import android.os.Looper;
import android.provider.Settings;
import android.text.InputType;
import android.view.View;
import android.view.WindowManager;
import android.widget.Button;
import android.widget.CheckBox;
import android.widget.EditText;
import android.widget.LinearLayout;
import android.widget.ProgressBar;
import android.widget.ScrollView;
import android.widget.TextView;

// plain views: buttons, the status and the log's tail, polled from the pipeline twice a second
public class MainActivity extends Activity {
    private TextView status, access, logView;
    private ProgressBar progress;
    private ScrollView scroll;
    private CheckBox debugInfo, ignoreMismatch;
    private EditText jobs;
    private final Handler handler = new Handler(Looper.getMainLooper());
    private String lastTail = "";

    @Override
    protected void onCreate(Bundle saved) {
        super.onCreate(saved);
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        int pad = dp(12);
        LinearLayout root = new LinearLayout(this);
        root.setOrientation(LinearLayout.VERTICAL);
        root.setPadding(pad, pad, pad, pad);

        TextView title = new TextView(this);
        title.setText("BlackQuest Compile Test");
        title.setTextSize(22);
        root.addView(title);
        TextView about = new TextView(this);
        about.setText("Recompiles your default.xbe to C++ and compiles it with clang on this headset, timing every step. "
                + "Put default.xbe or the disc image in /storage/emulated/0/Black. It doesn't run the game.");
        root.addView(about);

        access = new TextView(this);
        root.addView(access);

        LinearLayout row = new LinearLayout(this);
        row.setOrientation(LinearLayout.HORIZONTAL);
        row.addView(button("File access", v -> openAccessSettings()));
        row.addView(button("Run / resume", v -> start(false)));
        row.addView(button("Clean run", v -> start(true)));
        row.addView(button("Stop", v -> {
            Pipeline.stopRequested = true;
            Spawn.killAll();
        }));
        root.addView(row);

        LinearLayout opts = new LinearLayout(this);
        opts.setOrientation(LinearLayout.HORIZONTAL);
        debugInfo = new CheckBox(this);
        debugInfo.setText("-g, as the real build");
        debugInfo.setChecked(true);
        opts.addView(debugInfo);
        ignoreMismatch = new CheckBox(this);
        ignoreMismatch.setText("run even if the sha1 doesn't match");
        opts.addView(ignoreMismatch);
        TextView jl = new TextView(this);
        jl.setText("   jobs (0 = auto): ");
        opts.addView(jl);
        jobs = new EditText(this);
        jobs.setInputType(InputType.TYPE_CLASS_NUMBER);
        jobs.setText("0");
        jobs.setMinEms(3);
        opts.addView(jobs);
        root.addView(opts);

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
        // am start -e run clean|resume: the service isn't exported, so adb starts a run through here
        String run = getIntent().getStringExtra("run");
        if (getIntent().hasExtra("jobs")) jobs.setText(String.valueOf(getIntent().getIntExtra("jobs", 0)));
        if (run != null) start(run.equals("clean"));
    }

    private Button button(String text, View.OnClickListener l) {
        Button b = new Button(this);
        b.setText(text);
        b.setAllCaps(false);
        b.setOnClickListener(l);
        return b;
    }

    private int dp(int v) {
        return Math.round(v * getResources().getDisplayMetrics().density);
    }

    private void start(boolean clean) {
        if (Pipeline.running) return;
        int j = 0;
        try {
            j = Integer.parseInt(jobs.getText().toString().trim());
        } catch (NumberFormatException ignored) {
        }
        Intent i = new Intent(this, CompileService.class)
                .putExtra(CompileService.EXTRA_CLEAN, clean)
                .putExtra(CompileService.EXTRA_DEBUG, debugInfo.isChecked())
                .putExtra(CompileService.EXTRA_IGNORE, ignoreMismatch.isChecked())
                .putExtra(CompileService.EXTRA_JOBS, Math.max(0, j));
        Pipeline.status = "Starting...";
        startForegroundService(i);
    }

    private final Runnable poll = new Runnable() {
        @Override
        public void run() {
            boolean ok = Build.VERSION.SDK_INT < 30 || Environment.isExternalStorageManager();
            access.setText(ok ? "All files access: granted" : "All files access: NOT granted (tap File access)");
            status.setText(Pipeline.status);
            progress.setMax(Math.max(1, Pipeline.progressTotal));
            progress.setProgress(Pipeline.progressDone);
            String t = Pipeline.tailText();
            if (!t.equals(lastTail)) {
                lastTail = t;
                logView.setText(t + (Pipeline.logPath.isEmpty() ? "" : "\nlog: " + Pipeline.logPath));
                scroll.post(() -> scroll.fullScroll(View.FOCUS_DOWN));
            }
            handler.postDelayed(this, 500);
        }
    };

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
            requestPermissions(new String[] {android.Manifest.permission.READ_EXTERNAL_STORAGE}, 1);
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
}
