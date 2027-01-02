plugins {
    alias(libs.plugins.android.library)
    alias(libs.plugins.compose.compiler)
}

base.archivesName.set("lux-compose")

val repositoryRoot = rootDir.resolve("../..").canonicalFile
val generatedKotlin = layout.buildDirectory.dir("generated/lux/kotlin")

val syncGeneratedKotlin = tasks.register<Sync>("syncGeneratedKotlin") {
    from(repositoryRoot.resolve("antumbra/generated")) {
        include("DesignTokens.kt")
    }
    into(generatedKotlin)
}

val syncTestAssets = tasks.register<Sync>("syncTestAssets") {
    from(repositoryRoot.resolve("test/umbra/demux/fixtures")) {
        include("rotated_270.mp4")
    }
    from(repositoryRoot.resolve("test/umbra/ui/golden")) {
        include("*.json")
        into("ui-vectors")
    }
    into(layout.buildDirectory.dir("generated/lux/testAssets"))
}

android {
    namespace = "cat.lux.compose"
    compileSdk = providers.gradleProperty("lux.compileSdk").get().toInt()

    defaultConfig {
        minSdk = providers.gradleProperty("lux.minSdk").get().toInt()
        testInstrumentationRunner = "androidx.test.runner.AndroidJUnitRunner"
    }

    buildFeatures {
        compose = true
    }

    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_17
        targetCompatibility = JavaVersion.VERSION_17
    }

    sourceSets.named("main") {
        kotlin.directories.add("build/generated/lux/kotlin")
        res.directories.add(repositoryRoot.resolve("antumbra/generated/android/res").path)
        res.directories.add(repositoryRoot.resolve("antumbra/generated/ui_strings/android/res").path)
    }

    sourceSets.named("androidTest") {
        kotlin.directories.add(rootDir.resolve("test-support").path)
        assets.directories.add(repositoryRoot.resolve("test/fixtures/web/mse_conformance").path)
        assets.directories.add("build/generated/lux/testAssets")
    }

    publishing {
        singleVariant("release")
    }

    packaging {
        resources.excludes += "/META-INF/{AL2.0,LGPL2.1}"
    }
}

composeCompiler {
    stabilityConfigurationFiles.add(layout.projectDirectory.file("compose-stability.conf"))
}

tasks.configureEach {
    if (name != syncGeneratedKotlin.name && name != syncTestAssets.name && !name.startsWith("clean")) {
        dependsOn(syncGeneratedKotlin, syncTestAssets)
    }
}

dependencies {
    api(project(":core"))
    api(platform(libs.androidx.compose.bom))
    api(libs.androidx.compose.runtime)
    api(libs.androidx.compose.ui)
    implementation(libs.androidx.compose.animation)
    implementation(libs.androidx.compose.foundation)
    implementation(libs.androidx.activity.compose)
    testImplementation(libs.junit)
    debugImplementation(libs.androidx.compose.ui.test.manifest)
    androidTestImplementation(libs.androidx.compose.ui.test.junit4)
    androidTestImplementation(libs.androidx.compose.ui.test.junit4.accessibility)
    androidTestImplementation(libs.androidx.test.espresso.core)
    androidTestImplementation(libs.androidx.test.runner)
    androidTestImplementation(libs.androidx.test.ext.junit)
    androidTestImplementation(libs.junit)
}
