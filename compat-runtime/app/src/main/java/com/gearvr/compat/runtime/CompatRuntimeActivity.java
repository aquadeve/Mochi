package com.gearvr.compat.runtime;

import android.app.Activity;
import android.os.Bundle;
import android.widget.TextView;

/**
 * Simple diagnostic / status activity for the Gear VR Compatibility Runtime.
 */
public class CompatRuntimeActivity extends Activity {

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);

        TextView tv = new TextView(this);
        tv.setText(
            "Gear VR Compatibility Runtime\n\n" +
            "Status: Running (PoC)\n\n" +
            "This app provides GVR-backed head tracking to Gear VR apps on Mirage Solo.\n\n" +
            "Install this runtime, then use the patching tools in poc/ to prepare Gear VR APKs."
        );
        tv.setPadding(32, 32, 32, 32);
        setContentView(tv);
    }
}
