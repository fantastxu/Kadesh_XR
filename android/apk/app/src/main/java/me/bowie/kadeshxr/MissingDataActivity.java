package me.bowie.kadeshxr;

import android.app.Activity;
import android.content.Intent;
import android.graphics.Color;
import android.graphics.Typeface;
import android.os.Bundle;
import android.text.method.LinkMovementMethod;
import android.text.util.Linkify;
import android.util.TypedValue;
import android.view.Gravity;
import android.view.View;
import android.widget.Button;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;

import java.io.File;

/**
 * Shown instead of the game when the game data is not on the headset. It is a plain 2D
 * activity (no immersive category, home space on Android XR), so it opens as a panel the player
 * can read; the immersive game would otherwise show a black view or quit.
 */
public class MissingDataActivity extends Activity {
    /** The files the game needs, exactly as named on the (case-sensitive) device. */
    static final String[] REQUIRED = {"Homeworld.big", "HW_Comp.vce", "HW_Music.wxd"};
    static final String INSTALL_URL = "https://github.com/fantastxu/Kadesh_XR/blob/main/INSTALL.md";

    /** The data directory: SDL_AndroidGetExternalStoragePath(), where the game looks. */
    static File dataDir(Activity a) {
        File dir = a.getExternalFilesDir(null);
        return dir != null ? dir : new File("/sdcard/Android/data/" + a.getPackageName() + "/files");
    }

    static boolean dataPresent(Activity a) {
        File dir = dataDir(a);
        for (String name : REQUIRED) {
            if (!new File(dir, name).isFile()) return false;
        }
        return true;
    }

    private TextView body;

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        int pad = dp(28);

        LinearLayout column = new LinearLayout(this);
        column.setOrientation(LinearLayout.VERTICAL);
        column.setPadding(pad, pad, pad, pad);
        column.setBackgroundColor(Color.rgb(10, 14, 28));

        TextView title = new TextView(this);
        title.setText("Kadesh XR needs the Homeworld game data");
        title.setTextColor(Color.WHITE);
        title.setTextSize(TypedValue.COMPLEX_UNIT_SP, 26);
        title.setTypeface(Typeface.DEFAULT_BOLD);
        column.addView(title);

        body = new TextView(this);
        body.setTextColor(Color.rgb(220, 228, 245));
        body.setTextSize(TypedValue.COMPLEX_UNIT_SP, 18);
        body.setLineSpacing(0, 1.2f);
        body.setPadding(0, dp(16), 0, dp(16));
        body.setTextIsSelectable(true);
        column.addView(body);

        LinearLayout buttons = new LinearLayout(this);
        buttons.setOrientation(LinearLayout.HORIZONTAL);
        buttons.setGravity(Gravity.END);
        Button retry = new Button(this);
        retry.setText("Check again");
        retry.setOnClickListener(new View.OnClickListener() {
            @Override public void onClick(View v) { checkAndStart(); }
        });
        Button exit = new Button(this);
        exit.setText("Exit");
        exit.setOnClickListener(new View.OnClickListener() {
            @Override public void onClick(View v) { finishAndRemoveTask(); }
        });
        buttons.addView(retry);
        buttons.addView(exit);
        column.addView(buttons);

        ScrollView scroll = new ScrollView(this);
        scroll.setBackgroundColor(Color.rgb(10, 14, 28));
        scroll.addView(column);
        setContentView(scroll);
    }

    @Override
    protected void onResume() {
        super.onResume();
        body.setText(message());
        Linkify.addLinks(body, Linkify.WEB_URLS);
        body.setMovementMethod(LinkMovementMethod.getInstance());
    }

    private void checkAndStart() {
        if (dataPresent(this)) {
            startActivity(new Intent(this, HomeworldActivity.class));
            finishAndRemoveTask();
        } else {
            body.setText(message());
            Linkify.addLinks(body, Linkify.WEB_URLS);
        }
    }

    private String message() {
        File dir = dataDir(this);
        String devicePath = "/sdcard/Android/data/" + getPackageName() + "/files/";
        StringBuilder sb = new StringBuilder();
        sb.append("Kadesh XR does not include any game data. Copy these three files from your own copy of ")
          .append("Homeworld Remastered Collection (Steam) to the headset:\n\n");
        for (String name : REQUIRED) {
            boolean ok = new File(dir, name).isFile();
            sb.append(ok ? "    [found]     " : "    [MISSING] ").append(name).append('\n');
        }
        if (!new File(dir, "Homeworld.big").isFile() && new File(dir, "homeworld.big").isFile()) {
            sb.append("\nFound homeworld.big: rename it to Homeworld.big (capital H).\n");
        }
        sb.append("\nWhere to find them: in the game's Steam folder, under Homeworld1Classic/Data ")
          .append("(Steam > Library > Homeworld Remastered Collection > Manage > Browse local files).\n")
          .append("Rename homeworld.big to Homeworld.big (with a capital H).\n\n")
          .append("Copy them to this folder on the headset:\n    ").append(devicePath).append('\n')
          .append("(with the headset connected to a computer by USB: open the headset's storage, then Android > data > ")
          .append(getPackageName()).append(" > files)\n\n")
          .append("Step-by-step guide and helper scripts for Windows, macOS and Linux:\n    ")
          .append(INSTALL_URL).append("\n\n")
          .append("Then choose Check again, or start Kadesh XR again.\n")
          .append("Note: uninstalling the app deletes these files and your saved games.");
        return sb.toString();
    }

    private int dp(int v) {
        return Math.round(v * getResources().getDisplayMetrics().density);
    }
}
