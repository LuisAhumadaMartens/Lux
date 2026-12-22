plugins {
    alias(libs.plugins.android.application)
}

base.archivesName.set("android-sample")

android {
    namespace = "cat.lux.sample"
    compileSdk = providers.gradleProperty("lux.compileSdk").get().toInt()

    defaultConfig {
        applicationId = "cat.lux.sample"
        minSdk = providers.gradleProperty("lux.minSdk").get().toInt()
        targetSdk = providers.gradleProperty("lux.compileSdk").get().toInt()
        versionCode = 1
        versionName = providers.gradleProperty("lux.version").get()
    }

    buildTypes {
        release {
            isMinifyEnabled = true
            isShrinkResources = true
            proguardFiles(getDefaultProguardFile("proguard-android-optimize.txt"))
            signingConfig = signingConfigs.getByName("debug")
        }
    }

    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_17
        targetCompatibility = JavaVersion.VERSION_17
    }
}

dependencies {
    implementation(project(":core"))
}
