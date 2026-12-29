plugins {
    alias(libs.plugins.android.application)
}

base.archivesName.set("android-sample")

val generatedPresets = layout.buildDirectory.dir("generated/sample/assets")
val syncPresets = tasks.register<Sync>("syncPresets") {
    from(rootDir.resolve("../../tools/site/demo/presets.json"))
    into(generatedPresets)
}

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

    sourceSets.named("main") {
        assets.srcDir(generatedPresets.get().asFile)
    }

    packaging {
        resources.excludes += "/META-INF/{AL2.0,LGPL2.1}"
    }
}

tasks.configureEach {
    if (name != syncPresets.name && !name.startsWith("clean")) {
        dependsOn(syncPresets)
    }
}

dependencies {
    implementation(project(":compose"))
    implementation(libs.androidx.activity.compose)
}
