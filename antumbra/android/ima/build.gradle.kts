plugins {
    alias(libs.plugins.android.library)
}

base.archivesName.set("lux-ima")

android {
    namespace = "cat.lux.ima"
    compileSdk = providers.gradleProperty("lux.compileSdk").get().toInt()

    defaultConfig {
        minSdk = providers.gradleProperty("lux.minSdk").get().toInt()
    }

    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_17
        targetCompatibility = JavaVersion.VERSION_17
    }

    publishing {
        singleVariant("release")
    }
}

dependencies {
    api(project(":core"))
    implementation(libs.ima)
    testImplementation(libs.junit)
}
