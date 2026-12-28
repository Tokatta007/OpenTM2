package com.badalibi.opentm2;

import android.app.*;
import android.content.*;
import android.content.pm.*;
import android.net.Uri;
import android.provider.Settings;
import android.widget.TextView;
import java.io.*;
import java.net.*;
import java.nio.charset.StandardCharsets;
import java.security.MessageDigest;
import java.util.*;
import java.util.zip.ZipFile;
import org.json.*;

/** Public Android builds. The official release feed remains a fallback. */
final class ReleaseCheck {
    private static final String REPO="Tokatta007/OpenTM2";
    private static final String API="https://api.github.com/repos/"+REPO+"/releases/latest";
    private final SetupActivity owner;
    final TextView label;
    boolean downloading;
    private boolean checking;
    private volatile boolean cancelled;
    void cancel(){cancelled=true;}
    private void checkActive()throws InterruptedIOException{
        if(cancelled)throw new InterruptedIOException("Update cancelled");
    }
    private boolean awaitingPermission;
    private long lastCheck;
    private JSONObject candidate;
    private String tag;
    static String displayVersion(String name){
        int split=name.indexOf("-android.");
        if(split<0)return name;
        String alpha=name.substring(split+9);
        if(alpha.matches("[1-9][0-9]{1,7}") && Integer.parseInt(alpha)>=12){
            int end=alpha.length()-1;
            alpha=alpha.substring(0,end)+"."+alpha.substring(end);
        }
        return name.substring(0,split)+"  ·  Alpha "+alpha;
    }
    ReleaseCheck(SetupActivity a,TextView t){
        owner=a;label=t;
        t.setOnClickListener(v->{if(!checking && !downloading){if(candidate==null)check();else offer();}});
    }
    void resume(){
        if(awaitingPermission){
            awaitingPermission=false;
            if(candidate!=null && owner.getPackageManager().canRequestPackageInstalls())startDownload();
            else label.setText("Installation permission needed  ·  Tap to retry");
        }else if(lastCheck==0 || android.os.SystemClock.elapsedRealtime()-lastCheck>900000)check();
    }
    private HttpURLConnection open(String link)throws IOException{
        checkActive();
        HttpURLConnection c=(HttpURLConnection)new URL(link).openConnection();
        c.setUseCaches(false);
        c.setRequestProperty("Cache-Control","no-cache");
        c.setRequestProperty("User-Agent","OpenTM2-Android");
        c.setConnectTimeout(7000);c.setReadTimeout(15000);
        if(c.getResponseCode()!=200 || !"https".equals(c.getURL().getProtocol())){
            c.disconnect();throw new IOException("Release unavailable");
        }
        return c;
    }
    private JSONObject latest(String url)throws Exception{
        HttpURLConnection c=open(url);
        try(InputStream in=c.getInputStream();ByteArrayOutputStream data=new ByteArrayOutputStream()){
            byte[] buf=new byte[8192];int n;
            while((n=in.read(buf))!=-1){
                checkActive();
                if(data.size()+n>1048576)throw new IOException();
                data.write(buf,0,n);
            }
            return new JSONObject(data.toString(StandardCharsets.UTF_8.name()));
        }finally{c.disconnect();}
    }
    private static int compare(String a,String b){
        String[] x=a.substring(1).split("\\."),y=b.split("-")[0].split("\\.");
        for(int i=0;i<3;i++){
            int diff=Integer.compare(Integer.parseInt(x[i]),Integer.parseInt(y[i]));
            if(diff!=0)return diff;
        }
        return 0;
    }
    void check(){
        if(cancelled || checking || downloading)return;
        lastCheck=android.os.SystemClock.elapsedRealtime();
        checking=true;candidate=null;label.setText("Checking Android updates…");
        new Thread(()->{
            try{
                PackageInfo installed=owner.getPackageManager().getPackageInfo(owner.getPackageName(),0);
                JSONObject release=latest(API);
                String version=release.getString("tag_name");
                if(!version.matches("v[0-9]{1,6}\\.[0-9]{1,6}\\.[0-9]{1,6}") ||
                   release.optBoolean("draft") || release.optBoolean("prerelease"))throw new IOException();
                JSONArray assets=release.getJSONArray("assets");
                int cmp=compare(version,installed.versionName);
                JSONObject selected=null;
                for(int i=0;i<assets.length() && cmp>=0;i++){
                    JSONObject a=assets.getJSONObject(i);
                    String name=a.optString("name").toLowerCase(Locale.ROOT);
                    if(!name.startsWith("opentm2") || !name.endsWith(".apk") ||
                        name.contains("x86") || name.contains("armeabi") || name.contains("debug"))continue;
                    if(!a.optString("browser_download_url").startsWith("https://github.com/"+REPO+"/releases/download/"+version+"/"))continue;
                    if(!a.optString("digest").matches("sha256:[0-9a-fA-F]{64}"))continue;
                    if(owner.getPreferences(0).getLong("checkedApk",-1)==a.getLong("id"))continue;
                    selected=a;
                    if(name.contains("arm64"))break;
                }
                final JSONObject apk=selected;
                owner.runOnUiThread(()->{
                    if(owner.isFinishing()||owner.isDestroyed())return;
                    checking=false;candidate=apk;tag=version;
                    label.setText(apk!=null?"Android "+tag+"  ·  Tap to review":
                        "Official "+tag+"  ·  No Android update");
                });
            }catch(Exception e){
                owner.runOnUiThread(()->{if(cancelled)return;checking=false;label.setText("Update check unavailable  ·  Retry");});
            }
        },"ReleaseCheck").start();
    }
    private void offer(){
        long bytes=candidate.optLong("size",0);
        if(bytes<=0 || bytes>1024L*1024*1024){label.setText("Unexpected package size");return;}
        new AlertDialog.Builder(owner).setTitle("OpenTM2 "+tag)
            .setMessage("Download the Android update ("+((bytes+1048575)/1048576)+" MB)? Android will ask before installing.")
            .setNegativeButton("Later",null).setPositiveButton("Update",(dialog,w)->{
                if(!owner.getPackageManager().canRequestPackageInstalls()){
                    awaitingPermission=true;
                    label.setText("Allow app updates, then return here");
                    try{owner.startActivity(new Intent(Settings.ACTION_MANAGE_UNKNOWN_APP_SOURCES,
                            Uri.parse("package:"+owner.getPackageName())));}
                    catch(ActivityNotFoundException e){awaitingPermission=false;label.setText("App updates disabled on this device");}
                    return;
                }
                startDownload();
            }).show();
    }
    private void startDownload(){
        if(cancelled || downloading || candidate==null)return;
        downloading=true;label.setText("Downloading update…");
        long bytes=candidate.optLong("size",0);
        new Thread(()->download(bytes),"AndroidUpdate").start();
    }
    private void download(long expected){
        File file=null;
        String message="Update failed  ·  Tap to retry";
        try{
            file=File.createTempFile("release-",".apk",owner.getCacheDir());
            MessageDigest sha=MessageDigest.getInstance("SHA-256");
            HttpURLConnection c=open(candidate.getString("browser_download_url"));
            byte[] buf=new byte[65536];long done=0;int prev=-1,n;
            try(InputStream in=c.getInputStream();FileOutputStream out=new FileOutputStream(file)){
                while((n=in.read(buf))!=-1){
                    checkActive();
                    done+=n;
                    if(done>expected || owner.isFinishing() || owner.isDestroyed())throw new IOException();
                    sha.update(buf,0,n);out.write(buf,0,n);
                    int percent=(int)(100*done/expected);
                    if(percent!=prev){prev=percent;owner.runOnUiThread(()->label.setText("Downloading  "+percent+"%"));}
                }
            }finally{c.disconnect();}
            checkActive();
            StringBuilder hash=new StringBuilder("sha256:");
            for(byte b:sha.digest())hash.append(String.format(Locale.ROOT,"%02x",b&255));
            if(done!=expected || !hash.toString().equalsIgnoreCase(candidate.getString("digest")))throw new IOException();
            PackageManager pm=owner.getPackageManager();
            PackageInfo now=pm.getPackageInfo(owner.getPackageName(),PackageManager.GET_SIGNING_CERTIFICATES);
            PackageInfo next=pm.getPackageArchiveInfo(file.getAbsolutePath(),PackageManager.GET_SIGNING_CERTIFICATES);
            if(next==null || !now.packageName.equals(next.packageName) || next.signingInfo==null ||
                    !Arrays.equals(now.signingInfo.getApkContentsSigners(),next.signingInfo.getApkContentsSigners())){
                message="Different app or signing key  ·  Update skipped";return;
            }
            if(candidate.has("versionCode") && (next.getLongVersionCode()!=candidate.getLong("versionCode") ||
                    !candidate.getString("versionName").equals(next.versionName))){
                message="Release changed  ·  Check again";return;
            }
            if(next.getLongVersionCode()<=now.getLongVersionCode()){
                owner.getPreferences(0).edit().putLong("checkedApk",candidate.getLong("id")).apply();
                message="No newer Android build  ·  Tap to check";return;
            }
            try(ZipFile apk=new ZipFile(file)){
                if(apk.getEntry("lib/arm64-v8a/libmain.so")==null){message="No ARM64 game found";return;}
            }
            if(cancelled || owner.isFinishing() || owner.isDestroyed())return;
            PackageInstaller installer=pm.getPackageInstaller();
            PackageInstaller.SessionParams params=new PackageInstaller.SessionParams(PackageInstaller.SessionParams.MODE_FULL_INSTALL);
            params.setAppPackageName(now.packageName);params.setSize(expected);
            int id=installer.createSession(params);
            try(PackageInstaller.Session s=installer.openSession(id)){
                try(InputStream in=new FileInputStream(file);OutputStream out=s.openWrite("base.apk",0,expected)){
                    while((n=in.read(buf))!=-1){checkActive();out.write(buf,0,n);}
                    s.fsync(out);
                }
                Intent result=new Intent(owner,UpdateResult.class);
                int flags=PendingIntent.FLAG_UPDATE_CURRENT;
                if(android.os.Build.VERSION.SDK_INT>=31)flags|=PendingIntent.FLAG_MUTABLE;
                checkActive();
                s.commit(PendingIntent.getActivity(owner,id,result,flags).getIntentSender());
                message="Installer opened  ·  Tap to check";
            }catch(Exception e){installer.abandonSession(id);throw e;}
        }catch(Exception e){android.util.Log.w("OpenTM2","Update could not be installed",e);}
        finally{
            if(file!=null)file.delete();
            final String result=message;
            owner.runOnUiThread(()->{if(cancelled)return;downloading=false;candidate=null;label.setText(result);});
        }
    }
}
