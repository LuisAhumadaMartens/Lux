plugins {
    alias(libs.plugins.android.library)
}

base.archivesName.set("lux-compose")

android {
    namespace = "cat.lux.compose"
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
}
