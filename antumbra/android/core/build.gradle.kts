plugins {
    alias(libs.plugins.android.library)
}

base.archivesName.set("lux-core")

val repositoryRoot = rootDir.resolve("../..").canonicalFile
val generatedKotlin = layout.buildDirectory.dir("generated/lux/kotlin")

val syncGeneratedKotlin = tasks.register<Sync>("syncGeneratedKotlin") {
    from(repositoryRoot.resolve("antumbra/generated")) {
        include("Abi.kt", "ErrorCode.kt")
    }
    into(generatedKotlin)
}

android {
    namespace = "cat.lux.core"
    compileSdk = providers.gradleProperty("lux.compileSdk").get().toInt()
    ndkVersion = libs.versions.ndk.get()

    defaultConfig {
        minSdk = providers.gradleProperty("lux.minSdk").get().toInt()
        consumerProguardFiles("consumer-rules.pro")
        testInstrumentationRunner = "androidx.test.runner.AndroidJUnitRunner"
        ndk {
            abiFilters += providers.gradleProperty("lux.abis").get().split(",")
        }
        externalNativeBuild {
            cmake {
                arguments += listOf(
                    "-DCMAKE_TOOLCHAIN_FILE=${repositoryRoot.resolve("cmake/toolchains/android-vcpkg.cmake").invariantSeparatorsPath}",
                    "-DANDROID_STL=c++_shared",
                    "-DANDROID_SUPPORT_FLEXIBLE_PAGE_SIZES=ON",
                    "-DCMAKE_CXX_SCAN_FOR_MODULES=OFF",
                    "-DLUX_PORT=none",
                    "-DLUX_BUILD_TESTS=OFF",
                    "-DLUX_BUILD_UI=ON",
                    "-DLUX_BUILD_ADS=OFF",
                    "-DLUX_WARNINGS_AS_ERRORS=ON",
                    "-DVCPKG_MANIFEST_MODE=ON",
                    "-DVCPKG_APPLOCAL_DEPS=OFF",
                )
                targets += "lux_android_jni"
            }
        }
    }

    buildTypes {
        named("debug") {
            externalNativeBuild {
                cmake {
                    targets += "lux_android_capability_test"
                    targets += "lux_android_audio_test"
                    targets += "lux_android_video_test"
                }
            }
        }
    }

    externalNativeBuild {
        cmake {
            path = repositoryRoot.resolve("CMakeLists.txt")
        }
    }

    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_17
        targetCompatibility = JavaVersion.VERSION_17
    }

    sourceSets.named("main") {
        kotlin.directories.add("build/generated/lux/kotlin")
        kotlin.directories.add(repositoryRoot.resolve("penumbra/android/java").path)
    }

    publishing {
        singleVariant("release")
    }
}

tasks.configureEach {
    if (name != syncGeneratedKotlin.name && !name.startsWith("clean")) {
        dependsOn(syncGeneratedKotlin)
    }
}

dependencies {
    androidTestImplementation(libs.androidx.test.runner)
    androidTestImplementation(libs.androidx.test.ext.junit)
    androidTestImplementation(libs.junit)
}
