package com.badalibi.opentm2;

import android.app.*;
import android.content.*;
import android.database.Cursor;
import android.net.Uri;
import android.os.*;
import android.provider.DocumentsContract;
import android.provider.DocumentsContract.Document;
import android.view.*;
import android.widget.Toast;
import java.io.*;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.StandardCopyOption;
import java.security.MessageDigest;
import org.json.*;
import java.util.*;
import java.util.regex.*;

/** The menu before the game (Menus' screens): play, update, touch controls, report a bug; the disc's files the first time. */
public final class SetupActivity extends Activity implements ReleaseCheck.Listener {
    private MenuView menu;
    private volatile boolean busy,closing,stopped; // stopped: Cancel
    private boolean foreground,crashed,reporting;
    private static final Object importLock=new Object();
    private Thread importer;
    private File disc;
    private ReleaseCheck releases;
    private String version="",problem="",said="";
    private long trackBytes; // copied so far, for the bar
    @Override public void onCreate(Bundle saved){
        super.onCreate(saved);
        disc=new File(getFilesDir(),"Disc");
        try{version=getPackageManager().getPackageInfo(getPackageName(),0).versionName.split("-")[0];}
        catch(android.content.pm.PackageManager.NameNotFoundException ignored){}
        TouchPad.useFullDisplay(getWindow());
        try{menu=new MenuView(this,this::picked);}
        catch(IOException e){throw new IllegalStateException(e);} // (the package's own file)
        setContentView(menu);
        menu.requestFocus();
        releases=new ReleaseCheck(this,this);
        if(Build.VERSION.SDK_INT>=30){ // a run that closed badly since the last look
            ApplicationExitInfo e=BugReport.lastCrash(this);
            if(e!=null && e.getTimestamp()>getPreferences(0).getLong("crashSeen",0)){
                crashed=true;
                getPreferences(0).edit().putLong("crashSeen",e.getTimestamp()).apply();
            }
        }
    }
    private void immersive(){
        getWindow().getDecorView().setSystemUiVisibility(View.SYSTEM_UI_FLAG_FULLSCREEN|
            View.SYSTEM_UI_FLAG_HIDE_NAVIGATION|View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY|
            View.SYSTEM_UI_FLAG_LAYOUT_STABLE|View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION|
            View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN);
    }
    @Override public void onWindowFocusChanged(boolean focus){super.onWindowFocusChanged(focus);if(focus)immersive();}
    @Override protected void onResume(){
        super.onResume();
        foreground=true;
        if(closing)return;
        menu.pictures(new File(getFilesDir(),"ui"));
        if(!busy)refresh();
        if(!busy)releases.resume();
    }
    @Override protected void onPause(){foreground=false;super.onPause();}
    private void cancelWork(){
        closing=true;
        if(importer!=null)importer.interrupt();
        if(releases!=null)releases.cancel();
        getWindow().clearFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
    }
    private void closeLauncher(){
        if(closing)return;
        cancelWork();
        if(isTaskRoot())finishAndRemoveTask();else finish();
    }
    @Override public void onBackPressed(){if(busy || releases.downloading)picked(MenuArt.CANCEL);else closeLauncher();}
    @Override protected void onDestroy(){cancelWork();super.onDestroy();}
    private void checkOpen()throws InterruptedIOException{
        if(closing || stopped || Thread.currentThread().isInterrupted())throw new InterruptedIOException("");
    }
    private boolean ready(){return new File(disc,"game.cue").isFile();}
    private boolean setupFailed(){ // the game was started, and its menus' pictures were never made
        return ready() && new File(getFilesDir(),"OpenTM2.log").isFile() && !new File(getFilesDir(),"ui/setup.txt").exists();
    }
    private void refresh(){
        busy=false;
        getWindow().clearFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        if(releases.downloading)menu.show(Menus.updating(releases.tag(),releases.percent()));
        else if(!ready())menu.show(Menus.first(problem));
        else if(crashed)menu.show(Menus.crashed());
        else menu.show(Menus.main(version,releases.available()?releases.tag():"",said.isEmpty()?releases.words():said,setupFailed()));
    }
    @Override public void releaseChanged(){if(!closing && !isDestroyed() && !busy)refresh();}
    private void picked(int id){
        if(closing)return;
        if(id==MenuArt.CANCEL){
            stopped=true;
            if(importer!=null)importer.interrupt();
            if(releases.downloading)releases.stop();
            return;
        }
        if(id==MenuArt.QUIT){closeLauncher();return;}
        if(busy || releases.downloading)return;
        said="";
        switch(id){
            case MenuArt.PLAY:prepare(null);break;
            case MenuArt.UPDATE:releases.pick();break;
            case MenuArt.TOUCH:startActivity(new Intent(this,LayoutActivity.class));break;
            case MenuArt.REPORT:report();break;
            case MenuArt.DISC:
                try{startActivityForResult(new Intent(Intent.ACTION_OPEN_DOCUMENT_TREE),7);}
                catch(ActivityNotFoundException e){problem="This device has no folder picker, so the disc files can't be chosen.";refresh();}
                break;
            default:break;
        }
    }
    private void report(){
        if(reporting)return;
        reporting=true;
        new Thread(()->{
            String where=null;
            try{where=BugReport.save(this);}
            catch(IOException | RuntimeException e){android.util.Log.w("OpenTM2","The report was not saved",e);}
            final String saved=where;
            runOnUiThread(()->{
                reporting=false;
                if(closing || isFinishing() || isDestroyed())return;
                crashed=false;
                Toast.makeText(this,saved==null?"The log could not be saved.":
                    "Saved to "+saved+"\nAttach it to a new post.",Toast.LENGTH_LONG).show();
                said=saved==null?"The log could not be saved.":"Saved to Downloads. Attach it to a new post on Discord.";
                refresh();
                if(saved==null)return;
                try{startActivity(new Intent(Intent.ACTION_VIEW,Uri.parse(BugReport.DISCORD)));}
                catch(ActivityNotFoundException e){said="Saved to Downloads. The bug reports are at "+BugReport.DISCORD.substring(8);refresh();}
            });
        },"BugReport").start();
    }
    @Override protected void onActivityResult(int request,int result,Intent data){
        super.onActivityResult(request,result,data);
        if(request==7 && result==RESULT_OK && data!=null && data.getData()!=null)prepare(data.getData());
    }
    private void step(String line,int percent){
        runOnUiThread(()->{
            if(closing || isDestroyed() || !busy)return;
            menu.show(Menus.progress("GETTING YOUR DISC READY",line,percent,true));
        });
    }
    private void prepare(Uri tree){
        if(closing || busy || releases.downloading)return;
        busy=true;stopped=false;problem="";
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        if(tree!=null)step("Reading the folder.",0);
        importer=new Thread(()->{
            try{
                synchronized(importLock){
                    checkOpen();
                    installAssets();
                    checkOpen();
                    if(tree!=null)importDisc(tree);
                }
                runOnUiThread(()->{
                    if(closing || isDestroyed() || isFinishing())return;
                    crashed=false;
                    refresh();
                    if(!foreground)return;
                    startActivity(new Intent(this,GameActivity.class));
                    finish();
                });
            }catch(Exception e){
                runOnUiThread(()->{
                    if(closing || isFinishing() || isDestroyed())return;
                    String words=stopped?"":e instanceof IOException && e.getMessage()!=null && !e.getMessage().isEmpty()?e.getMessage():
                        "That folder could not be read. Try one on the device itself.";
                    if(ready())said=words;else problem=words;
                    refresh();
                });
            }
        },"Import");
        importer.start();
    }
    private static String digest(InputStream in)throws Exception{
        MessageDigest sha=MessageDigest.getInstance("SHA-256");
        int n;byte[] buf=new byte[65536];
        while((n=in.read(buf))!=-1)sha.update(buf,0,n);
        StringBuilder result=new StringBuilder();
        for(byte b:sha.digest())result.append(String.format(Locale.ROOT,"%02x",b&255));
        return result.toString();
    }
    private void installAssets() throws Exception{
        File root=getFilesDir(),stamp=new File(root,"assets-2");
        File installed=new File(root,"runtime-index.json");
        long version=getPackageManager().getPackageInfo(getPackageName(),0).getLongVersionCode();
        if(installed.isFile() && stamp.exists() && getPreferences(0).getLong("runtimeVersion",-1)==version)return;
        JSONObject previous=installed.exists()?new JSONObject(new String(Files.readAllBytes(installed.toPath()),StandardCharsets.UTF_8)):new JSONObject();
        byte[] index;
        try(InputStream in=getAssets().open("runtime-index.json");ByteArrayOutputStream out=new ByteArrayOutputStream()){
            transfer(in,out,2L<<20);index=out.toByteArray();
        }
        JSONObject next=new JSONObject(new String(index,StandardCharsets.UTF_8));
        for(Iterator<String> it=next.keys();it.hasNext();){
            checkOpen();
            String path=it.next();
            JSONArray info=next.getJSONArray(path),old=previous.optJSONArray(path);
            String desired=info.getString(0),before=old==null?info.getString(1):old.getString(0);
            File target=new File(root,path);
            if(!target.getCanonicalPath().startsWith(root.getCanonicalPath()+File.separator) ||
               !(path.startsWith("mods/") || path.startsWith("art/") || path.startsWith("fonts/")))throw new IOException("Invalid asset path");
            if(target.isFile()){
                if(desired.equals(before))continue;
                // Preserve local edits. On Alpha 02 use the original PC asset hash.
                try(InputStream in=new FileInputStream(target)){if(!digest(in).equals(before))continue;}
            }
            File parent=target.getParentFile();
            if(!parent.isDirectory() && !parent.mkdirs())throw new IOException("Could not create app storage.");
            File tmp=new File(parent,target.getName()+".installing");
            try{
                try(InputStream in=getAssets().open("runtime/"+path);FileOutputStream out=new FileOutputStream(tmp)){
                    transfer(in,out,32L<<20);
                }
                Files.move(tmp.toPath(),target.toPath(),StandardCopyOption.ATOMIC_MOVE,StandardCopyOption.REPLACE_EXISTING);
            }finally{tmp.delete();}
        }
        File ini=new File(getFilesDir(),"OpenTM2.ini");
        if(!ini.exists()){
            try(InputStream in=getAssets().open("mod-defaults.ini")){
                Files.copy(in,ini.toPath());
            }
        }
        File pending=new File(root,"runtime-index.installing");
        Files.write(pending.toPath(),index);
        Files.move(pending.toPath(),installed.toPath(),StandardCopyOption.ATOMIC_MOVE,StandardCopyOption.REPLACE_EXISTING);
        stamp.createNewFile();
        getPreferences(0).edit().putLong("runtimeVersion",version).apply();
    }
    private String trackLine; // (while the tracks are copied)
    private long discBytes;
    private int percent(){return discBytes<=0?0:(int)Math.min(99,100*trackBytes/discBytes);}
    private long transfer(InputStream in,OutputStream out,long max) throws IOException{
        byte[] buf=new byte[128*1024]; int n; long size=0;
        if(in==null)throw new IOException("Could not open a file in the selected folder.");
        while((n=in.read(buf))!=-1){
            checkOpen();
            if((size+=n)>max)throw new IOException("Disc file is larger than expected.");
            out.write(buf,0,n);
            if(trackLine!=null){
                int before=percent();
                trackBytes+=n;
                if(percent()!=before)step(trackLine,percent());
            }
        }
        return size;
    }
    private void importDisc(Uri tree) throws IOException{
        ContentResolver resolver=getContentResolver();
        Map<String,Uri> files=new TreeMap<>(String.CASE_INSENSITIVE_ORDER);
        Uri children=DocumentsContract.buildChildDocumentsUriUsingTree(tree,DocumentsContract.getTreeDocumentId(tree));
        String[] cols={Document.COLUMN_DISPLAY_NAME, Document.COLUMN_DOCUMENT_ID, Document.COLUMN_SIZE};
        Map<String,Long> sizes=new TreeMap<>(String.CASE_INSENSITIVE_ORDER);
        trackLine=null;trackBytes=discBytes=0;
        try(Cursor c=resolver.query(children,cols,null,null,null)){
            if(c==null)throw new IOException("That folder could not be read. Try one on the device itself.");
            while(c.moveToNext()){
                checkOpen();
                String name=c.getString(0);
                if(name==null)continue;
                files.put(name,DocumentsContract.buildDocumentUriUsingTree(tree,c.getString(1)));
                sizes.put(name,c.isNull(2)?0:c.getLong(2));
            }
        }
        Uri cue=null;
        for(String n:files.keySet())if(n.toLowerCase(Locale.ROOT).endsWith(".cue")){
            if(cue!=null)throw new IOException("That folder has more than one .cue file. Leave only the PlayStation one.");
            cue=files.get(n);
        }
        if(cue==null)throw new IOException("No .cue file in that folder. If yours is a .zip, extract it first.");
        ByteArrayOutputStream buffer=new ByteArrayOutputStream();
        try(InputStream in=resolver.openInputStream(cue)){transfer(in,buffer,1024*1024);}
        String sheet=buffer.toString("UTF-8").replace("\ufeff","");
        Pattern spec=Pattern.compile("(?im)^[ \\t]*FILE[ \\t]+(?:\"([^\"]+)\"|(\\S+))[ \\t]+BINARY[ \\t]*\\r?$");
        Matcher matcher=spec.matcher(sheet);
        StringBuffer normalized=new StringBuffer();
        List<Uri> tracks=new ArrayList<>();
        while(matcher.find()){
            String name=matcher.group(1)!=null?matcher.group(1):matcher.group(2);
            if(!files.containsKey(name))throw new IOException("A track is missing from that folder: "+name);
            if(tracks.size()>=99)throw new IOException("Too many tracks in this cue sheet.");
            tracks.add(files.get(name));
            discBytes+=sizes.get(name);
            matcher.appendReplacement(normalized,"FILE \"track"+tracks.size()+".bin\" BINARY");
        }
        matcher.appendTail(normalized);
        if(tracks.isEmpty() || !sheet.toUpperCase(Locale.ROOT).contains("MODE2/2352"))
            throw new IOException("That is not the PlayStation version of Twisted Metal 2 (USA).");
        for(String line:normalized.toString().split("\\R"))
            if(line.trim().toUpperCase(Locale.ROOT).startsWith("FILE") && !line.matches("FILE \"track[0-9]+\\.bin\" BINARY"))
                throw new IOException("Those tracks are in another format. Use the .cue and its .bin files.");
        if(!disc.isDirectory() && !disc.mkdirs())throw new IOException("Cannot create the disc directory.");
        // Only an unsuccessful first setup can be re-imported. Invalidate its marker
        // before writing tracks so an interrupted import can never be launched.
        checkOpen();
        Files.deleteIfExists(new File(disc,"game.cue").toPath());
        long remaining=900L*1024*1024;
        for(int i=0;i<tracks.size();i++){
            checkOpen();
            trackLine="Copying track "+(i+1)+" of "+tracks.size()+". You only do this once.";
            step(trackLine,percent());
            File track=new File(disc,"track"+(i+1)+".bin");
            try(InputStream in=resolver.openInputStream(tracks.get(i));OutputStream out=new FileOutputStream(track)){
                long size=transfer(in,out,remaining);
                if(size==0 || size%2352!=0)throw new IOException("Track "+(i+1)+" is incomplete. Check the .bin files.");
                remaining-=size;
            }
            if(i==0){
                try(RandomAccessFile f=new RandomAccessFile(track,"r")){
                    byte[] head=new byte[(int)Math.min(1024*1024,f.length())];
                    f.readFully(head);
                    if(!new String(head,StandardCharsets.ISO_8859_1).contains("SCUS_943.06"))
                        throw new IOException("That is another disc. Choose Twisted Metal 2 (USA), SCUS-94306.");
                }
            }
        }
        File pending=new File(disc,"import.tmp");
        Files.write(pending.toPath(),normalized.toString().getBytes(StandardCharsets.UTF_8));
        Files.move(pending.toPath(),new File(disc,"game.cue").toPath());
    }
}

