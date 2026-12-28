package com.badalibi.opentm2;

import android.app.*;
import android.content.*;
import android.net.Uri;
import android.os.*;
import android.provider.MediaStore;
import java.io.*;
import java.nio.charset.StandardCharsets;
import java.text.SimpleDateFormat;
import java.util.*;

/** Report a Bug: the game's logs and Android's own record of how it closed, as one text file in Downloads. */
final class BugReport {
    static final String DISCORD="https://discord.gg/gZua6nTA4s"; // (an invite to the bug reports channel)
    private static final int MOST=3<<20; // a log's newest bytes
    /** The last time the game closed badly, or null. */
    static ApplicationExitInfo lastCrash(Context c){
        if(Build.VERSION.SDK_INT<30)return null;
        try{
            for(ApplicationExitInfo e:exits(c)){
                if(!e.getProcessName().endsWith(":game"))continue;
                return reason(e)!=null?e:null; // (only how the newest run ended)
            }
        }catch(RuntimeException ignored){}
        return null;
    }
    private static List<ApplicationExitInfo> exits(Context c){
        return c.getSystemService(ActivityManager.class).getHistoricalProcessExitReasons(c.getPackageName(),0,12);
    }
    private static String reason(ApplicationExitInfo e){
        switch(e.getReason()){
            case ApplicationExitInfo.REASON_ANR:return "stopped responding";
            case ApplicationExitInfo.REASON_CRASH:return "crash (Java)";
            case ApplicationExitInfo.REASON_CRASH_NATIVE:return "crash (native)";
            default:return null;
        }
    }
    /** Writes the report; returns where the player finds it. */
    static String save(Context c)throws IOException{
        String name="OpenTM2-bug-report-"+new SimpleDateFormat("yyyy-MM-dd-HHmmss",Locale.ROOT).format(new Date())+".txt";
        byte[] text=build(c).getBytes(StandardCharsets.UTF_8);
        if(Build.VERSION.SDK_INT>=29){
            ContentValues v=new ContentValues();
            v.put(MediaStore.Downloads.DISPLAY_NAME,name);
            v.put(MediaStore.Downloads.MIME_TYPE,"text/plain");
            v.put(MediaStore.Downloads.IS_PENDING,1);
            ContentResolver r=c.getContentResolver();
            Uri u=r.insert(MediaStore.Downloads.EXTERNAL_CONTENT_URI,v);
            if(u==null)throw new IOException("Downloads is not available.");
            try{
                try(OutputStream out=r.openOutputStream(u)){
                    if(out==null)throw new IOException("Downloads is not available.");
                    out.write(text);
                }
                v.clear();v.put(MediaStore.Downloads.IS_PENDING,0);r.update(u,v,null,null);
            }catch(IOException | RuntimeException e){r.delete(u,null,null);throw e;}
            return "Downloads: "+name;
        }
        File dir=c.getExternalFilesDir(null); // (Android 9: Downloads would need a permission of its own)
        if(dir==null)throw new IOException("The storage is not available.");
        try(OutputStream out=new FileOutputStream(new File(dir,name))){out.write(text);}
        return "Android/data/"+c.getPackageName()+"/files: "+name;
    }
    private static String build(Context c){
        StringBuilder s=new StringBuilder("OpenTM2 bug report\n");
        try{s.append("Version: ").append(c.getPackageManager().getPackageInfo(c.getPackageName(),0).versionName).append('\n');}
        catch(android.content.pm.PackageManager.NameNotFoundException ignored){}
        s.append("Device: ").append(Build.MANUFACTURER).append(' ').append(Build.MODEL).append('\n')
            .append("Android: ").append(Build.VERSION.RELEASE).append(" (API ").append(Build.VERSION.SDK_INT).append(")\n");
        if(Build.VERSION.SDK_INT>=30)try{endings(c,s);}catch(RuntimeException ignored){}
        log(c,s,"OpenTM2.log","The game's log");
        log(c,s,"OpenTM2-prev.log","The log of the run before");
        return Scrub.clean(s.toString());
    }
    private static void endings(Context c,StringBuilder s){
        s.append("\n==== How the game closed (Android's record, newest first)\n");
        int traces=0;
        for(ApplicationExitInfo e:exits(c)){
            String why=reason(e);
            s.append(new Date(e.getTimestamp())).append("  ").append(e.getProcessName().endsWith(":game")?"game":"menu").append("  ")
                .append(why!=null?why:e.getReason()==ApplicationExitInfo.REASON_LOW_MEMORY?"closed: low memory":"closed (reason "+e.getReason()+")")
                .append("  memory ").append(e.getRss()/1024).append(" MB");
            if(e.getDescription()!=null)s.append("  ").append(e.getDescription());
            s.append('\n');
            if(why==null || traces>=2)continue;
            try(InputStream in=e.getTraceInputStream()){
                if(in==null)continue;
                traces++;
                byte[] t=read(in,4<<20);
                s.append(e.getReason()==ApplicationExitInfo.REASON_CRASH_NATIVE?Tombstone.text(t):head(new String(t,StandardCharsets.UTF_8),60000)).append('\n');
            }catch(IOException ignored){}
        }
    }
    private static String head(String s,int most){return s.length()>most?s.substring(0,most)+"\n...":s;}
    private static byte[] read(InputStream in,int most)throws IOException{
        ByteArrayOutputStream out=new ByteArrayOutputStream();
        byte[] buf=new byte[65536];int n;
        while(out.size()<most && (n=in.read(buf))!=-1)out.write(buf,0,Math.min(n,most-out.size()));
        return out.toByteArray();
    }
    private static void log(Context c,StringBuilder s,String file,String title){
        try(RandomAccessFile f=new RandomAccessFile(new File(c.getFilesDir(),file),"r")){
            byte[] b=new byte[(int)Math.min(f.length(),MOST)];
            f.seek(f.length()-b.length);f.readFully(b);
            s.append("\n==== ").append(title).append(b.length<f.length()?" (its end)":"").append('\n')
                .append(new String(b,StandardCharsets.UTF_8)).append('\n');
        }catch(IOException ignored){}
    }
}
