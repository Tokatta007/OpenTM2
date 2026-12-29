package opentm2.com;

import android.app.Activity;
import android.os.Bundle;
import android.os.Process;
import android.view.*;
import java.io.File;
import org.libsdl.app.SDLActivity;

public final class GameActivity extends SDLActivity {
    private static native void setButtons(int mask);
    private static native void setAxes(long axes);
    private TouchPad pad;
    private MenuView loading; // the first start: the menus' pictures being made
    private static MenuArt.Screen making(int percent){
        MenuArt.Screen m=Menus.progress("MAKING THE MENUS","From your disc, the first time only.",percent,true);
        m.rows.clear();return m;
    }
    private android.app.AlertDialog exitDialog;
    // While the game is on: a LAN server hears the other phones' search (Android drops broadcasts otherwise), and Wi-Fi
    // doesn't doze between packets.
    private android.net.wifi.WifiManager.MulticastLock hears;
    private android.net.wifi.WifiManager.WifiLock awake;
    private void wifi(boolean on){
        try{
            if(hears==null){
                android.net.wifi.WifiManager w=(android.net.wifi.WifiManager)getApplicationContext().getSystemService(WIFI_SERVICE);
                if(w==null)return;
                hears=w.createMulticastLock("OpenTM2");hears.setReferenceCounted(false);
                awake=w.createWifiLock(android.os.Build.VERSION.SDK_INT>=29?android.net.wifi.WifiManager.WIFI_MODE_FULL_LOW_LATENCY
                    :android.net.wifi.WifiManager.WIFI_MODE_FULL_HIGH_PERF,"OpenTM2");awake.setReferenceCounted(false);
            }
            if(on){hears.acquire();awake.acquire();}else{hears.release();awake.release();}
        }catch(RuntimeException e){android.util.Log.w("OpenTM2","Wi-Fi lock",e);} // (the game plays without)
    }
    @Override protected void onResume(){super.onResume();wifi(true);}
    @Override protected String[] getArguments(){
        return new String[]{"--game="+new File(getFilesDir(),"Disc/game.cue").getAbsolutePath()};
    }
    @Override protected void onCreate(Bundle state){
        super.onCreate(state);
        if(mBrokenLibraries || mLayout==null)return;
        TouchPad.useFullDisplay(getWindow());
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        pad=new TouchPad(this,getPreferences(0).getBoolean("touch",true),new TouchPad.Output(){
            public void buttons(int mask){setButtons(mask);}
            public void axes(long packed){setAxes(packed);}
            public void shown(boolean on){getPreferences(0).edit().putBoolean("touch",on).apply();}
            public void edit(){startActivityForResult(new android.content.Intent(GameActivity.this,LayoutActivity.class),451);}
        });
        mLayout.addView(pad,new ViewGroup.LayoutParams(-1,-1));
        if(!new File(getFilesDir(),"ui/setup.txt").exists()){
            try{loading=new MenuView(this,id->{});loading.show(making(0));}
            catch(java.io.IOException e){throw new IllegalStateException(e);} // (the package's own file)
            mLayout.addView(loading,new ViewGroup.LayoutParams(-1,-1));
        }
        immersive();
    }
    public void showProgress(int percent){
        runOnUiThread(()->{
            if(loading==null)return;
            if(percent>=100){loading.setVisibility(View.GONE);loading=null;}
            else loading.show(making(Math.max(0,percent)));
        });
    }
    private void immersive(){
        getWindow().getDecorView().setSystemUiVisibility(View.SYSTEM_UI_FLAG_FULLSCREEN|
            View.SYSTEM_UI_FLAG_HIDE_NAVIGATION|View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY|
            View.SYSTEM_UI_FLAG_LAYOUT_STABLE|View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION|
            View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN);
    }
    @Override public void onWindowFocusChanged(boolean focus){
        super.onWindowFocusChanged(focus);
        if(focus)immersive(); else if(pad!=null)pad.release();
    }
    // Android Back remains available even when the native game is busy loading.
    // Leave gamepad and mouse back events with SDL.
    @Override public boolean dispatchKeyEvent(KeyEvent event){
        if(event.getKeyCode()==KeyEvent.KEYCODE_BACK &&
            !event.isFromSource(InputDevice.SOURCE_GAMEPAD) &&
            !event.isFromSource(InputDevice.SOURCE_JOYSTICK) &&
            !event.isFromSource(InputDevice.SOURCE_MOUSE)){
            if(event.getAction()==KeyEvent.ACTION_UP && !event.isCanceled())onBackPressed();
            return true;
        }
        return super.dispatchKeyEvent(event);
    }
    @Override public void onBackPressed(){
        if(isFinishing() || isDestroyed() || (exitDialog!=null && exitDialog.isShowing()))return;
        exitDialog=new android.app.AlertDialog.Builder(this)
            .setTitle("Close OpenTM2?")
            .setMessage("Any unsaved progress will be lost.")
            .setNegativeButton("Stay",null)
            .setPositiveButton("Close",(d,w)->{
                getWindow().clearFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
                if(isTaskRoot())finishAndRemoveTask();else finish();
            }).show();
    }
    @Override protected void onPause(){if(pad!=null)pad.release();wifi(false);super.onPause();}
    @Override protected void onDestroy(){
        if(exitDialog!=null)exitDialog.dismiss();
        super.onDestroy();
        // SDL and the game's native globals require a fresh process on the next launch.
        // This Activity is the only component in :game. The launcher lives separately.
        if(isFinishing())Process.killProcess(Process.myPid());
    }
    @Override protected void onActivityResult(int request,int result,android.content.Intent data){
        super.onActivityResult(request,result,data);
        if(request==451 && result==RESULT_OK && pad!=null)pad.reload();
    }
}
