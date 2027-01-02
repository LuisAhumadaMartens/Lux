plugins {
    alias(libs.plugins.android.library)
    `maven-publish`
}

base.archivesName.set("lux-ima")

val repositoryRoot = rootDir.resolve("../..").canonicalFile
val imaEmulatorTests = providers.gradleProperty("lux.imaEmulatorTests").orNull == "true"

android {
    namespace = "cat.lux.ima"
    compileSdk = providers.gradleProperty("lux.compileSdk").get().toInt()

    defaultConfig {
        minSdk = providers.gradleProperty("lux.minSdk").get().toInt()
        testInstrumentationRunner = "androidx.test.runner.AndroidJUnitRunner"
    }

    compileOptions {
        isCoreLibraryDesugaringEnabled = imaEmulatorTests
        sourceCompatibility = JavaVersion.VERSION_17
        targetCompatibility = JavaVersion.VERSION_17
    }

    sourceSets.named("androidTest") {
        kotlin.directories.add(rootDir.resolve("test-support").path)
        assets.directories.add(repositoryRoot.resolve("test/umbra/demux/fixtures").path)
    }

    if (!imaEmulatorTests) {
        publishing {
            singleVariant("release")
        }
    }
}

androidComponents {
    beforeVariants(selector().withBuildType("release")) { variant ->
        variant.enable = !imaEmulatorTests
    }
    beforeVariants(selector().withBuildType("debug")) { variant ->
        variant.androidTest.enable = imaEmulatorTests
    }
}

if (!imaEmulatorTests) {
    afterEvaluate {
        publishing.publications.register<MavenPublication>("release") {
            artifactId = "lux-ima"
            from(components["release"])
        }
    }
}

dependencies {
    api(project(":core"))
    implementation(libs.ima)
    testImplementation(libs.junit)
    if (imaEmulatorTests) {
        coreLibraryDesugaring(libs.test.desugar.jdk.libs)
    }
    androidTestImplementation(project(":compose"))
    androidTestImplementation(libs.androidx.activity.compose)
    androidTestImplementation(libs.androidx.test.core)
    androidTestImplementation(libs.androidx.test.runner)
    androidTestImplementation(libs.androidx.test.ext.junit)
    androidTestImplementation(libs.junit)
}
