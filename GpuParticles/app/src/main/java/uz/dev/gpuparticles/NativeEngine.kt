package uz.dev.gpuparticles

/**
 * C++ bilan JNI ko'prigi.
 * JNI nomlari: Java_uz_dev_gpuparticles_NativeEngine_<metod>
 *
 * Oqimlar (threading):
 *  - nativeInit / nativeResize / nativeDrawFrame / nativeTouch / nativeReset / nativeDestroy
 *    faqat GL oqimida chaqiriladi (GLSurfaceView yoki queueEvent orqali).
 *  - nativeSet* va nativeStats / nativeGpuInfo UI oqimidan chaqiriladi (C++ tomonda atomic/mutex).
 */
object NativeEngine {

    init {
        System.loadLibrary("native-lib")
    }

    external fun nativeInit(width: Int, height: Int)
    external fun nativeResize(width: Int, height: Int)
    external fun nativeDrawFrame()

    /** action: 0 = down, 1 = move, 2 = up, 3 = cancel */
    external fun nativeTouch(action: Int, pointerId: Int, x: Float, y: Float)

    external fun nativeSetPaused(value: Boolean)
    external fun nativeSetGravity(value: Boolean)
    external fun nativeSetCubes(value: Boolean)
    external fun nativeSetCollision(value: Boolean)
    external fun nativeSetAdaptive(value: Boolean)
    external fun nativeSetTargetParticles(count: Int)
    external fun nativeSetForce(force: Float)
    external fun nativeReset()

    /** [fps, frameMs, cpuMs, activeParticles, cubeCount] */
    external fun nativeStats(): FloatArray
    external fun nativeGpuInfo(): String
    external fun nativeDestroy()
}
