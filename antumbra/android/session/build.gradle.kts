plugins {
    alias(libs.plugins.android.library)
}

base.archivesName.set("lux-session")

android {
    namespace = "cat.lux.session"
    compileSdk = providers.gradleProperty("lux.compileSdk").get().toInt()
    compileSdkExtension = providers.gradleProperty("lux.compileSdkExtension").get().toInt()

    defaultConfig {
        minSdk = providers.gradleProperty("lux.minSdk").get().toInt()
        testInstrumentationRunner = "androidx.test.runner.AndroidJUnitRunner"
    }

    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_17
        targetCompatibility = JavaVersion.VERSION_17
    }

    publishing {
        singleVariant("release")
    }
}

kotlin {
    explicitApi()
}

dependencies {
    api(project(":core"))
    api(libs.androidx.media3.session)
    testImplementation(libs.junit)
    androidTestImplementation(libs.androidx.test.core)
    androidTestImplementation(libs.androidx.test.runner)
    androidTestImplementation(libs.androidx.test.ext.junit)
    androidTestImplementation(libs.junit)
}
