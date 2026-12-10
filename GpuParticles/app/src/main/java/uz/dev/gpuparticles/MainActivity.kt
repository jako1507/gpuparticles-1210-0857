package uz.dev.gpuparticles

import android.app.ActivityManager
import android.content.Context
import android.os.Bundle
import android.os.Handler
import android.os.Looper
import android.view.Display
import android.view.View
import android.view.WindowManager
import android.widget.LinearLayout
import android.widget.TextView
import androidx.appcompat.app.AppCompatActivity
import androidx.core.view.ViewCompat
import androidx.core.view.WindowCompat
import androidx.core.view.WindowInsetsCompat
import androidx.core.view.WindowInsetsControllerCompat
import androidx.core.view.updatePadding
import com.google.android.material.button.MaterialButton
import com.google.android.material.slider.Slider
import com.google.android.material.switchmaterial.SwitchMaterial
import java.util.Locale

class MainActivity : AppCompatActivity() {

    private lateinit var surface: EngineSurfaceView
    private lateinit var overlay: LinearLayout
    private lateinit var panel: LinearLayout
    private lateinit var errorText: TextView
    private lateinit var fpsText: TextView
    private lateinit var frameText: TextView
    private lateinit var cpuText: TextView
    private lateinit var countText: TextView
    private lateinit var screenText: TextView
    private lateinit var touchText: TextView
    private lateinit var gpuText: TextView
    private lateinit var forceLabel: TextView
    private lateinit var countLabel: TextView
    private lateinit var btnPause: MaterialButton

    private val handler = Handler(Looper.getMainLooper())
    private var paused = false
    private var panelShown = true
    private var gpuShown = false

    private val ticker = object : Runnable {
        override fun run() {
            updateHud()
            handler.postDelayed(this, 200L)
        }
    }

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        WindowCompat.setDecorFitsSystemWindows(window, false)
        setContentView(R.layout.activity_main)
        window.addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON)

        WindowInsetsControllerCompat(window, window.decorView).apply {
            hide(WindowInsetsCompat.Type.systemBars())
            systemBarsBehavior =
                WindowInsetsControllerCompat.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE
        }

        bindViews()
        applyInsets()
        setupControls()
        showDeviceInfo()

        surface.touchListener = { count, x, y ->
            touchText.text = if (count <= 0) {
                getString(R.string.touch_idle)
            } else {
                String.format(
                    Locale.US, getString(R.string.touch_fmt), count, x.toInt(), y.toInt()
                )
            }
        }

        if (supportsEs3()) {
            surface.start()
        } else {
            errorText.visibility = View.VISIBLE
            surface.visibility = View.GONE
        }
    }

    private fun bindViews() {
        surface = findViewById(R.id.surface)
        overlay = findViewById(R.id.overlay)
        panel = findViewById(R.id.panel)
        errorText = findViewById(R.id.errorText)
        fpsText = findViewById(R.id.fpsText)
        frameText = findViewById(R.id.frameText)
        cpuText = findViewById(R.id.cpuText)
        countText = findViewById(R.id.countText)
        screenText = findViewById(R.id.screenText)
        touchText = findViewById(R.id.touchText)
        gpuText = findViewById(R.id.gpuText)
        forceLabel = findViewById(R.id.forceLabel)
        countLabel = findViewById(R.id.countLabel)
        btnPause = findViewById(R.id.btnPause)
    }

    private fun applyInsets() {
        val base = (12 * resources.displayMetrics.density).toInt()
        ViewCompat.setOnApplyWindowInsetsListener(overlay) { view, insets ->
            val bars = insets.getInsets(WindowInsetsCompat.Type.systemBars())
            view.updatePadding(
                left = base + bars.left,
                top = base + bars.top,
                right = base + bars.right,
                bottom = base + bars.bottom
            )
            insets
        }
    }

    private fun setupControls() {
        forceLabel.text = String.format(Locale.US, getString(R.string.force_fmt), 1.0f)
        countLabel.text = String.format(Locale.US, getString(R.string.count_fmt), 50000)

        findViewById<Slider>(R.id.sliderForce).apply {
            setLabelFormatter { value -> String.format(Locale.US, "%.1fx", value / 10f) }
            addOnChangeListener { _, value, _ ->
                val force = value / 10f
                NativeEngine.nativeSetForce(force)
                forceLabel.text =
                    String.format(Locale.US, getString(R.string.force_fmt), force)
            }
        }

        findViewById<Slider>(R.id.sliderCount).apply {
            setLabelFormatter { value -> String.format(Locale.US, "%dk", (value / 1000f).toInt()) }
            addOnChangeListener { _, value, _ ->
                val count = value.toInt()
                NativeEngine.nativeSetTargetParticles(count)
                countLabel.text =
                    String.format(Locale.US, getString(R.string.count_fmt), count)
            }
        }

        findViewById<SwitchMaterial>(R.id.swGravity).setOnCheckedChangeListener { _, on ->
            NativeEngine.nativeSetGravity(on)
        }
        findViewById<SwitchMaterial>(R.id.swCubes).setOnCheckedChangeListener { _, on ->
            NativeEngine.nativeSetCubes(on)
        }
        findViewById<SwitchMaterial>(R.id.swCollision).setOnCheckedChangeListener { _, on ->
            NativeEngine.nativeSetCollision(on)
        }
        findViewById<SwitchMaterial>(R.id.swAdaptive).setOnCheckedChangeListener { _, on ->
            NativeEngine.nativeSetAdaptive(on)
        }
        findViewById<SwitchMaterial>(R.id.swHighHz).apply {
            setOnCheckedChangeListener { _, on -> applyHighRefreshRate(on) }
            isChecked = true
        }
        applyHighRefreshRate(true)

        btnPause.setOnClickListener {
            paused = !paused
            NativeEngine.nativeSetPaused(paused)
            btnPause.text = getString(if (paused) R.string.btn_resume else R.string.btn_pause)
        }

        findViewById<MaterialButton>(R.id.btnReset).setOnClickListener {
            surface.resetEngine()
        }

        findViewById<MaterialButton>(R.id.btnPanel).setOnClickListener {
            panelShown = !panelShown
            panel.visibility = if (panelShown) View.VISIBLE else View.GONE
        }
    }

    private fun showDeviceInfo() {
        val size = DisplayHelper.getScreenSize(this)
        val density = DisplayHelper.getDensity(this)
        val hz = DisplayHelper.getRefreshRate(this)
        val maxHz = DisplayHelper.getMaxRefreshRate(this)
        screenText.text = String.format(
            Locale.US, getString(R.string.screen_fmt), size[0], size[1], density, hz, maxHz
        )
        touchText.text = getString(R.string.touch_idle)
    }

    @Suppress("DEPRECATION")
    private fun applyHighRefreshRate(enable: Boolean) {
        val display = windowManager.defaultDisplay ?: return
        val modes: Array<Display.Mode> = display.supportedModes ?: return
        if (modes.isEmpty()) return
        val size = DisplayHelper.getScreenSize(this)

        var best: Display.Mode? = null
        for (mode in modes) {
            if (mode.physicalWidth == size[0] && mode.physicalHeight == size[1]) {
                if (best == null || mode.refreshRate > best.refreshRate) best = mode
            }
        }
        if (best == null) {
            for (mode in modes) {
                if (best == null || mode.refreshRate > best.refreshRate) best = mode
            }
        }

        val params = window.attributes
        params.preferredDisplayModeId = if (enable) (best?.modeId ?: 0) else 0
        window.attributes = params
    }

    private fun supportsEs3(): Boolean {
        val manager = getSystemService(Context.ACTIVITY_SERVICE) as ActivityManager
        val version = manager.deviceConfigurationInfo.reqGlEsVersion
        return version >= 0x00030000 || version == 0
    }

    private fun updateHud() {
        val stats = NativeEngine.nativeStats()
        val fps = stats[0]
        fpsText.text = String.format(Locale.US, "%.0f", fps)
        fpsText.setTextColor(
            when {
                fps >= 55f -> 0xFF4ADE80.toInt()
                fps >= 30f -> 0xFFFBBF24.toInt()
                else -> 0xFFF87171.toInt()
            }
        )
        frameText.text = String.format(Locale.US, "kadr: %.1f ms", stats[1])
        cpuText.text = String.format(Locale.US, "CPU (sim + render): %.2f ms", stats[2])
        countText.text = String.format(
            Locale.US, "zarracha: %,d · kub: %d", stats[3].toInt(), stats[4].toInt()
        )

        if (!gpuShown) {
            val info = NativeEngine.nativeGpuInfo()
            if (info.isNotEmpty() && !info.contains("kutilmoqda")) {
                gpuText.text = info
                gpuShown = true
            }
        }
    }

    override fun onResume() {
        super.onResume()
        surface.onResume()
        handler.post(ticker)
    }

    override fun onPause() {
        handler.removeCallbacks(ticker)
        surface.onPause()
        super.onPause()
    }

    override fun onDestroy() {
        handler.removeCallbacks(ticker)
        surface.releaseEngine()
        super.onDestroy()
    }

    override fun onWindowFocusChanged(hasFocus: Boolean) {
        super.onWindowFocusChanged(hasFocus)
        if (hasFocus) {
            WindowInsetsControllerCompat(window, window.decorView)
                .hide(WindowInsetsCompat.Type.systemBars())
        }
    }
}
