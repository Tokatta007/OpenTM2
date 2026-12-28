package com.badalibi.opentm2;

import android.app.*;
import android.content.*;
import android.content.pm.*;
import android.net.Uri;
import android.provider.Settings;
import java.io.*;
import java.net.*;
import java.nio.charset.StandardCharsets;
import java.security.MessageDigest;
import java.util.*;
import java.util.zip.ZipFile;
import org.json.*;

/** Update Game: the newest release's Android package on GitHub, downloaded and handed to Android's installer. */
final class ReleaseCheck {
    interface Listener{void releaseChanged();}
    private static final String REPO="Tokatta007/OpenTM2";
    private static final String API="https://api.github.com/repos/"+REPO+"/releases/latest";
    private final Activity owner;
    private final Listener listener;
    boolean downloading;
    private boolean checking;
    private int percent;
    private String words="Checks for a new version.";
    private volatile boolean cancelled,stopped; // closed for good; the download's Cancel
    void cancel(){cancelled=true;}
    void stop(){stopped=true;}
    private void checkActive()throws InterruptedIOException{
        if(cancelled || stopped)throw new InterruptedIOException("Update cancelled");
    }
    private boolean awaitingPermission;
    private long lastCheck;
    private JSONObject candidate;
    private String tag="";
    boolean available(){return candidate!=null;}
    String tag(){return tag;}
    int percent(){return percent;}
    String words(){return words;}
    private void say(String text){words=text;listener.releaseChanged();}
    ReleaseCheck(Activity a,Listener l){owner=a;listener=l;}
    /** The menu's Update Game row. */
    void pick(){if(!checking && !downloading){if(candidate==null)check();else offer();}}
    void resume(){
        if(awaitingPermission){
            awaitingPermission=false;
            if(candidate!=null && owner.getPackageManager().canRequestPackageInstalls())startDownload();
            else say("Android has not allowed OpenTM2 to install updates yet.");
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
        checking=true;candidate=null;say("Looking for a new version...");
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
                final String text=apk!=null?"Download and install "+version+".":cmp>0?version+" is out, but not for Android yet.":"You have the newest version.";
                owner.runOnUiThread(()->{
                    if(owner.isFinishing()||owner.isDestroyed())return;
                    checking=false;candidate=apk;tag=version;
                    say(text);
                });
            }catch(Exception e){
                owner.runOnUiThread(()->{if(cancelled)return;checking=false;say("Could not look for a new version. Are you online?");});
            }
        },"ReleaseCheck").start();
    }
    private void offer(){
        long bytes=candidate.optLong("size",0);
        if(bytes<=0 || bytes>1024L*1024*1024){say("That update's size is not right. Try again later.");return;}
        if(owner.getPackageManager().canRequestPackageInstalls()){startDownload();return;}
        awaitingPermission=true;
        say("Allow OpenTM2 to install updates, then come back.");
        try{owner.startActivity(new Intent(Settings.ACTION_MANAGE_UNKNOWN_APP_SOURCES,Uri.parse("package:"+owner.getPackageName())));}
        catch(ActivityNotFoundException e){awaitingPermission=false;say("This device doesn't let apps install updates.");}
    }
    private void startDownload(){
        if(cancelled || downloading || candidate==null)return;
        downloading=true;stopped=false;percent=0;listener.releaseChanged();
        long bytes=candidate.optLong("size",0);
        new Thread(()->download(bytes),"AndroidUpdate").start();
    }
    private void download(long expected){
        File file=null;
        String message="The update did not download. Try again.";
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
                    int now=(int)(100*done/expected);
                    if(now!=prev){prev=now;owner.runOnUiThread(()->{percent=now;listener.releaseChanged();});}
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
                message="That update is signed by someone else, so it was not installed.";return;
            }
            if(candidate.has("versionCode") && (next.getLongVersionCode()!=candidate.getLong("versionCode") ||
                    !candidate.getString("versionName").equals(next.versionName))){
                message="The release changed meanwhile. Try again.";return;
            }
            if(next.getLongVersionCode()<=now.getLongVersionCode()){
                owner.getPreferences(0).edit().putLong("checkedApk",candidate.getLong("id")).apply();
                message="You have the newest version.";return;
            }
            try(ZipFile apk=new ZipFile(file)){
                if(apk.getEntry("lib/arm64-v8a/libmain.so")==null){message="That update is not for this device.";return;}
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
                message="Android is asking you to confirm the update.";
            }catch(Exception e){installer.abandonSession(id);throw e;}
        }catch(Exception e){android.util.Log.w("OpenTM2","Update could not be installed",e);}
        finally{
            if(file!=null)file.delete();
            final String result=message;
            owner.runOnUiThread(()->{
                if(cancelled)return;
                downloading=false;
                boolean tried=stopped || result.endsWith("Try again.");
                if(!tried)candidate=null; // (stopped or failed: still there to download)
                say(stopped?"Download and install "+tag+".":result);
            });
        }
    }
}
