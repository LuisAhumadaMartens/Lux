plugins {
    alias(libs.plugins.android.library)
}

val repositoryRoot = rootDir.resolve("../..").canonicalFile

android {
    namespace = "cat.lux.penumbra.nettests"
    compileSdk = providers.gradleProperty("lux.compileSdk").get().toInt()
    ndkVersion = libs.versions.ndk.get()

    defaultConfig {
        minSdk = providers.gradleProperty("lux.minSdk").get().toInt()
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
                    "-DLUX_ANDROID_NETWORK_TESTS=ON",
                    "-DLUX_BUILD_UI=ON",
                    "-DLUX_BUILD_ADS=OFF",
                    "-DLUX_WARNINGS_AS_ERRORS=ON",
                    "-DVCPKG_MANIFEST_MODE=ON",
                    "-DVCPKG_APPLOCAL_DEPS=OFF",
                )
                targets += "lux_android_network_tests"
            }
        }
    }

    externalNativeBuild {
        cmake {
            path = repositoryRoot.resolve("CMakeLists.txt")
        }
    }

    sourceSets {
        getByName("main") {
            kotlin.directories.add("../../../penumbra/android/src/main/kotlin")
        }
    }

    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_17
        targetCompatibility = JavaVersion.VERSION_17
    }
}

androidComponents {
    beforeVariants(selector().withBuildType("release")) { variant ->
        variant.enable = false
    }
}

dependencies {
    implementation(libs.okhttp)
    androidTestImplementation(libs.androidx.test.runner)
    androidTestImplementation(libs.androidx.test.ext.junit)
    androidTestImplementation(libs.junit)
}
