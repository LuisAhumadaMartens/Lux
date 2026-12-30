plugins {
    alias(libs.plugins.android.library)
}

base.archivesName.set("lux-ima")

val repositoryRoot = rootDir.resolve("../..").canonicalFile

android {
    namespace = "cat.lux.ima"
    compileSdk = providers.gradleProperty("lux.compileSdk").get().toInt()

    defaultConfig {
        minSdk = providers.gradleProperty("lux.minSdk").get().toInt()
        testInstrumentationRunner = "androidx.test.runner.AndroidJUnitRunner"
    }

    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_17
        targetCompatibility = JavaVersion.VERSION_17
    }

    sourceSets.named("androidTest") {
        kotlin.directories.add(rootDir.resolve("test-support").path)
        assets.directories.add(repositoryRoot.resolve("test/umbra/demux/fixtures").path)
    }

    publishing {
        singleVariant("release")
    }
}

dependencies {
    api(project(":core"))
    implementation(libs.ima)
    testImplementation(libs.junit)
    androidTestImplementation(libs.androidx.test.core)
    androidTestImplementation(libs.androidx.test.runner)
    androidTestImplementation(libs.androidx.test.ext.junit)
    androidTestImplementation(libs.junit)
}
