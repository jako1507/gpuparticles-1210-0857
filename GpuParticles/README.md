# GpuParticles — Android GPU/CPU zarracha dvigateli

Kotlin + Java (UI, ekran o'lchami, touch) + C++ (JNI / NDK / CMake, OpenGL ES 3.0).
50 000 zarracha + 16 ta 3D kub, barmoq fizikasi, qorong'i (Dark) interfeys.

## Texnik to'plam (bir-biriga mos, pinlangan)
| Komponent | Versiya |
|---|---|
| JDK | 17 (Temurin) |
| Gradle | 8.7 |
| Android Gradle Plugin | 8.5.2 |
| Kotlin | 2.0.21 |
| NDK | 26.3.11579264 |
| CMake | 3.22.1 |
| compileSdk / targetSdk / minSdk | 34 / 34 / 24 |
| ABI | arm64-v8a, armeabi-v7a, x86_64 |

## GitHub Actions
Repo-ga push qiling. `.github/workflows/android-build.yml` avtomatik:
JDK 17 -> Android SDK -> NDK+CMake+platform 34 -> Gradle 8.7 -> `assembleDebug`.
Natija: **Artifacts -> GpuParticles-debug-apk** (o'rnatiladigan, debug kalit bilan imzolangan APK).
Qo'shimcha artifact: `gradle-wrapper` (gradlew, gradlew.bat, wrapper jar) — lokal ishlatish uchun.

## Lokal qurish
1. JDK 17 o'rnating, `JAVA_HOME` ni sozlang.
2. Android SDK + `ndk;26.3.11579264` + `cmake;3.22.1` + `platforms;android-34` o'rnating.
3. Loyiha ildizida: `gradle wrapper --gradle-version 8.7`
4. `./gradlew assembleDebug`  (Windows: `gradlew.bat assembleDebug`)
5. APK: `app/build/outputs/apk/debug/app-debug.apk`

`gradle-wrapper.jar` binar fayl bo'lgani uchun manba paketiga qo'shilmagan —
yuqoridagi 3-qadam yoki CI artifact'i uni yaratadi. CI `gradle` ni to'g'ridan-to'g'ri ishlatadi.

## Boshqaruv
- 1 barmoq: zarrachalarni tortadi + girdob (vortex) hosil qiladi.
- 2-barmoq: itaradi (repulsion).
- Kublar: barmoqdan qochadi, spring bilan orbitasiga qaytadi, aylanishda davom etadi.
- Slayderlar: barmoq kuchi (0.1x–3.0x), zarrachalar soni (5 000–50 000).
- Switchlar: gravitatsiya, kublar, kub-to'qnashuv, adaptiv sifat, yuqori Hz (120).
- PAUZA / RESET / SOZLASH tugmalari.

## Dvigatel arxitekturasi (C++)
- **SoA** (struct-of-arrays) zarracha xotirasi -> avto-vektorizatsiya (NEON), `-O3 -ffast-math`.
- **LUT trigonometriya** (4096 yozuv + chiziqli interpolyatsiya) — oqim maydoni uchun arzon `sin`.
- **Uniform spatial grid** (4 birlik katak) + linked-list -> zarracha/kub to'qnashuvi O(N), 16 kub emas.
- **OBB to'qnashuv**: zarracha kubning lokal fazosiga kvaternion bilan o'tkaziladi,
  minimal penetratsiya o'qi bo'yicha chiqariladi, tezlik 0.6 restitutsiya bilan qaytadi.
- **Instanced rendering**: 16 kub bitta `glDrawArraysInstanced` (kvaternion + rang instance atributlari).
- **50 000 zarracha bitta `glDrawArrays(GL_POINTS)`**, additive blending, `gl_PointCoord` bilan yumshoq glow.
- Bitta VBO yangilanadi (`glBufferSubData`, 800 KB/kadr), VAO holati keshlangan.
- Kamera: perspektiva + lookAt, sekin orbita; ekran -> dunyo ray/plane kesishuvi (touch 3D mapping).
- **Adaptiv sifat**: kadr vaqti 21 ms dan oshsa zarrachalar kamayadi, 17.5 ms dan past bo'lsa ko'payadi.
- FPS/camera/sim statistikasi `std::atomic` orqali UI oqimiga xavfsiz uzatiladi.

## Halol izoh
60–120 FPS cihazning GPU/CPU kuchiga va ekran Hziga bog'liq. Flagmanlarda 50 000 zarracha
120 Hz rejimda real; o'rta darajadagi cihazlarda adaptiv sifat sonni avtomatik kamaytiradi.
Fizika — soddalashtirilgan, lekin haqiqiy: kuchlar, semi-implicit Eyler integratsiyasi,
demping, tezlik chegarasi, chegara/kub to'qnashuvi va restitutsiya.
