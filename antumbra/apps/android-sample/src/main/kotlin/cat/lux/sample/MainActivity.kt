package cat.lux.sample

import android.app.Activity
import android.os.Bundle
import android.util.Log
import android.widget.TextView
import cat.lux.core.Lux

class MainActivity : Activity() {
    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        val version = Lux.apiVersion()
        Log.i(TAG, "C API version $version")
        setContentView(TextView(this).apply { text = "Lux C API version $version" })
    }

    private companion object {
        const val TAG = "LuxSample"
    }
}
