package uz.dev.gpuparticles;

import android.app.Activity;
import android.graphics.Rect;
import android.os.Build;
import android.util.DisplayMetrics;
import android.view.Display;
import android.view.WindowMetrics;

/** Java qismi: ekran o'lchami, zichlik va yangilanish chastotasini olish. */
public final class DisplayHelper {

    private DisplayHelper() {
    }

    /** Haqiqiy piksel o'lchami: [width, height]. */
    public static int[] getScreenSize(Activity activity) {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
            WindowMetrics metrics = activity.getWindowManager().getCurrentWindowMetrics();
            Rect bounds = metrics.getBounds();
            return new int[]{bounds.width(), bounds.height()};
        }
        return legacySize(activity);
    }

    @SuppressWarnings("deprecation")
    private static int[] legacySize(Activity activity) {
        Display display = activity.getWindowManager().getDefaultDisplay();
        DisplayMetrics metrics = new DisplayMetrics();
        display.getRealMetrics(metrics);
        return new int[]{metrics.widthPixels, metrics.heightPixels};
    }

    public static float getDensity(Activity activity) {
        return activity.getResources().getDisplayMetrics().density;
    }

    @SuppressWarnings("deprecation")
    public static float getRefreshRate(Activity activity) {
        return activity.getWindowManager().getDefaultDisplay().getRefreshRate();
    }

    @SuppressWarnings("deprecation")
    public static float getMaxRefreshRate(Activity activity) {
        Display display = activity.getWindowManager().getDefaultDisplay();
        float best = display.getRefreshRate();
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.M) {
            for (Display.Mode mode : display.getSupportedModes()) {
                if (mode.getRefreshRate() > best) {
                    best = mode.getRefreshRate();
                }
            }
        }
        return best;
    }
}
