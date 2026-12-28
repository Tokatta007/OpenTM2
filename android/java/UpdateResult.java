package com.badalibi.opentm2;

import android.app.Activity;
import android.content.Intent;
import android.content.pm.PackageInstaller;
import android.os.Bundle;
import android.widget.Toast;

/** Receives only the explicit pending intent created for our installation session. */
public final class UpdateResult extends Activity {
    @Override protected void onCreate(Bundle state){
        super.onCreate(state);
        int status=getIntent().getIntExtra(PackageInstaller.EXTRA_STATUS,PackageInstaller.STATUS_FAILURE);
        if(status==PackageInstaller.STATUS_PENDING_USER_ACTION){
            Intent confirm=getIntent().getParcelableExtra(Intent.EXTRA_INTENT);
            if(confirm!=null)startActivity(confirm);
        }else if(status!=PackageInstaller.STATUS_SUCCESS){
            Toast.makeText(this,"Update not installed",Toast.LENGTH_LONG).show();
        }
        finish();
    }
}
