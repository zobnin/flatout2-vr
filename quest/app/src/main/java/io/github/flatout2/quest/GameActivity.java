package io.github.flatout2.quest;

import android.app.NativeActivity;
import android.content.Context;
import android.content.Intent;
import android.os.Bundle;
import android.util.Log;

import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;

/** The game exits its process after native teardown. Keep the lock until then. */
public final class GameActivity extends NativeActivity {
    static final String CHECKED = "checkedForUpdate";
    private FileOutputStream lock;

    static FileOutputStream acquire(Context context) throws IOException {
        FileOutputStream stream = context.openFileOutput("game.lock", MODE_APPEND);
        try {
            if (stream.getChannel().tryLock() != null) return stream;
        } catch (IOException | RuntimeException e) {
            stream.close();
            throw e;
        }
        stream.close();
        return null;
    }

    @Override protected void onCreate(Bundle state) {
        super.onCreate(state);
        // Horizon can also launch the immersive component directly. Redirect
        // before onResume, when the native loop first creates the XR session.
        if (AppUpdate.enabled(this) && !getIntent().getBooleanExtra(CHECKED, false)) {
            startActivity(new Intent(this, InstallerActivity.class).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK));
            finish();
            return;
        }
        try {
            lock = acquire(this);
            File base = getExternalFilesDir(null);
            if (lock != null && base != null && new GameImport(base, null).installed()) return;
            if (lock != null) lock.close();
        } catch (IOException e) {
            Log.e("FO2VR", "Game storage unavailable", e);
        }
        startActivity(new Intent(this, InstallerActivity.class).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK)
                .putExtra(InstallerActivity.SHOW_INSTALLER, true));
        finish();
    }
}
