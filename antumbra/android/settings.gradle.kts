pluginManagement {
    repositories {
        google()
        mavenCentral()
        gradlePluginPortal()
    }
}

dependencyResolutionManagement {
    repositoriesMode.set(RepositoriesMode.FAIL_ON_PROJECT_REPOS)
    repositories {
        google()
        mavenCentral()
    }
}

rootProject.name = "lux-android"

include(":core", ":compose", ":ima", ":session", ":sample")
project(":sample").projectDir = file("../apps/android-sample")
include(":penumbra-network-tests")
project(":penumbra-network-tests").projectDir = file("../../test/penumbra_android/instrumented")
