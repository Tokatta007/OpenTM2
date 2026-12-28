package com.badalibi.opentm2;

import android.app.*;
import android.content.*;
import android.database.Cursor;
import android.graphics.*;
import android.graphics.drawable.*;
import android.net.Uri;
import android.os.*;
import android.provider.DocumentsContract;
import android.provider.DocumentsContract.Document;
import android.view.*;
import android.widget.*;
import java.io.*;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.StandardCopyOption;
import java.security.MessageDigest;
import org.json.*;
import java.util.*;
import java.util.regex.*;

public final class SetupActivity extends Activity {
    private TextView status;
    private Button play, choose, log, customize;
    private ProgressBar progress;
    private CheckBox touch;
    private volatile boolean busy;
    private volatile boolean closing;
    private boolean foreground;
    private static final Object importLock=new Object();
    private Thread importer;
    private File disc;
    private ReleaseCheck releases;
    private int dp(int n){return Math.round(n*getResources().getDisplayMetrics().density);}
    private TextView text(String label,int size,int color,boolean bold){
        TextView t=new TextView(this);
        t.setText(label); t.setTextSize(size); t.setTextColor(color);
        t.setTypeface(Typeface.create("sans-serif",bold?Typeface.BOLD:Typeface.NORMAL));
        return t;
    }
    private Button button(String label,boolean primary){
        Button b=new Button(this);
        b.setText(label); b.setTextSize(14); b.setTypeface(Typeface.DEFAULT_BOLD);
        b.setTextColor(primary?0xff100c08:0xfff6efe5);
        b.setMinHeight(dp(48));
        StateListDrawable states=new StateListDrawable();
        int[][] keys={{android.R.attr.state_pressed},{android.R.attr.state_focused},{}};
        for(int[] key:keys){
            GradientDrawable shape=new GradientDrawable();
            shape.setColor(key.length>0?(primary?0xffffbc66:0xff515358):(primary?0xffff793d:0xff282a2e));
            shape.setCornerRadius(dp(5)); states.addState(key,shape);
        }
        b.setBackground(states);
        return b;
    }
    @Override public void onCreate(Bundle saved){
        super.onCreate(saved);
        disc=new File(getFilesDir(),"Disc");
        LinearLayout root=new LinearLayout(this);
        root.setBackground(new GradientDrawable(GradientDrawable.Orientation.TL_BR,
            new int[]{0xff321b16,0xff121315,0xff0b0c0e}));
        root.setGravity(Gravity.CENTER_VERTICAL);
        root.setPadding(dp(28),0,dp(28),0);
        root.setOnApplyWindowInsetsListener((v,insets)->{
            root.setPadding(dp(28)+insets.getSystemWindowInsetLeft(),insets.getSystemWindowInsetTop(),
                 dp(28)+insets.getSystemWindowInsetRight(),insets.getSystemWindowInsetBottom());
            return insets;
        });
        LinearLayout brand=new LinearLayout(this); brand.setOrientation(LinearLayout.VERTICAL);
        TextView name=text("OpenTM2",56,0xfffff4df,true);
        name.setTypeface(Typeface.create("sans-serif-condensed",Typeface.BOLD_ITALIC));
        name.setAutoSizeTextTypeUniformWithConfiguration(22,62,1,android.util.TypedValue.COMPLEX_UNIT_SP);
        name.setSingleLine(true); name.setHorizontallyScrolling(false);
        brand.addView(name,new LinearLayout.LayoutParams(-1,dp(84)));
        String build="ANDROID ALPHA";
        try{
            String version=getPackageManager().getPackageInfo(getPackageName(),0).versionName;
            build="ANDROID     /     "+ReleaseCheck.displayVersion(version);
        }catch(android.content.pm.PackageManager.NameNotFoundException ignored){}
        brand.addView(text(build,11,0xffbfb7b2,true));
        TextView mods=text("Touch and controller support",13,0xfff0b28a,true);
        mods.setPadding(0,dp(13),0,0); brand.addView(mods);
        TextView updates=text("Checking Android updates…",14,0xffb5d7f4,true);
        updates.setPadding(0,dp(14),0,dp(10));updates.setFocusable(true);
        brand.addView(updates);
        releases=new ReleaseCheck(this,updates);
        brand.setPadding(0,0,dp(20),0);
        root.addView(brand,new LinearLayout.LayoutParams(0,-2,0.45f));
        LinearLayout panel=new LinearLayout(this);
        panel.setOrientation(LinearLayout.VERTICAL);
        panel.setPadding(0,dp(8),0,dp(8));
        root.addView(panel,new LinearLayout.LayoutParams(0,-2,0.55f));
        // Keep the exit reachable even when the content scrolls or setup is busy.
        LinearLayout header=new LinearLayout(this);
        header.setGravity(Gravity.CENTER_VERTICAL);
        TextView title=text("Twisted Metal 2",23,0xfffaf7f2,true);
        title.setSingleLine(true); title.setHorizontallyScrolling(false);
        title.setAutoSizeTextTypeUniformWithConfiguration(12,23,1,android.util.TypedValue.COMPLEX_UNIT_SP);
        header.addView(title,new LinearLayout.LayoutParams(0,dp(48),1f));
        Button close=button("Close",false);
        close.setContentDescription("Close OpenTM2");
        close.setOnClickListener(v->closeLauncher());
        header.addView(close,new LinearLayout.LayoutParams(dp(98),dp(48)));
        panel.addView(header);
        ScrollView pane=new ScrollView(this);
        LinearLayout body=new LinearLayout(this); body.setOrientation(LinearLayout.VERTICAL);
        body.setPadding(0,0,0,dp(6));
        pane.addView(body);
        panel.addView(pane,new LinearLayout.LayoutParams(-1,-2));
        status=text("",15,0xffdbd9d7,false);
        status.setPadding(0,dp(8),0,dp(5)); body.addView(status);
        progress=new ProgressBar(this,null,android.R.attr.progressBarStyleHorizontal);
        progress.setIndeterminate(true); progress.setVisibility(View.GONE); body.addView(progress);
        touch=new CheckBox(this); touch.setText("Show touch controls"); touch.setTextSize(15);
        touch.setChecked(getPreferences(0).getBoolean("touch",true));
        touch.setOnCheckedChangeListener((b,v)->getPreferences(0).edit().putBoolean("touch",v).apply());
        body.addView(touch);
        play=button("Play",true);
        play.setOnClickListener(v->prepare(null));
        body.addView(play);
        choose=button("Choose disc folder",!ready());
        choose.setOnClickListener(v->{
            try{startActivityForResult(new Intent(Intent.ACTION_OPEN_DOCUMENT_TREE),7);}
            catch(ActivityNotFoundException e){status.setText("A system folder picker is required to import your disc.");}
        });
        LinearLayout.LayoutParams lp=new LinearLayout.LayoutParams(-1,-2);
        lp.topMargin=dp(8); body.addView(choose,lp);
        customize=button("Edit touch controls",false);
        customize.setOnClickListener(v->startActivity(new Intent(this,LayoutActivity.class)));
        body.addView(customize,lp);
        log=button("View last game log",false);
        log.setOnClickListener(v->showLog());
        body.addView(log,lp);
        setContentView(root);
        refresh();
    }
    @Override protected void onResume(){
        super.onResume();
        foreground=true;
        if(closing)return;
        if(!busy)refresh();
        if(!busy && releases!=null)releases.resume();
    }
    @Override protected void onPause(){
        foreground=false;
        super.onPause();
    }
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
    @Override public void onBackPressed(){closeLauncher();}
    @Override protected void onDestroy(){
        cancelWork();
        super.onDestroy();
    }
    private void checkOpen()throws InterruptedIOException{
        if(closing || Thread.currentThread().isInterrupted())throw new InterruptedIOException("Setup cancelled");
    }
    private String recentExits(){
        if(Build.VERSION.SDK_INT<30)return "";
        StringBuilder text=new StringBuilder();
        try{
            ActivityManager manager=getSystemService(ActivityManager.class);
            for(ApplicationExitInfo exit:manager.getHistoricalProcessExitReasons(getPackageName(),0,12)){
                String reason;
                switch(exit.getReason()){
                    case ApplicationExitInfo.REASON_ANR:reason="App stopped responding";break;
                    case ApplicationExitInfo.REASON_CRASH:reason="App crash";break;
                    case ApplicationExitInfo.REASON_CRASH_NATIVE:reason="Native crash";break;
                    case ApplicationExitInfo.REASON_LOW_MEMORY:reason="Low memory";break;
                    default:continue;
                }
                text.append(new Date(exit.getTimestamp())).append("  ")
                    .append(exit.getProcessName().endsWith(":game")?"Game":"Launcher")
                    .append(" — ").append(reason).append('\n');
            }
        }catch(RuntimeException ignored){}
        return text.length()==0?"":"\n\nRecent Android reports\n"+text;
    }
    private void showLog(){
        log.setEnabled(false);
        new Thread(()->{
            String report=readLog()+recentExits();
            runOnUiThread(()->{
                if(closing || isFinishing() || isDestroyed())return;
                log.setEnabled(true);
                if(!foreground || busy)return;
                TextView content=text(report,13,0xfffaf7f2,false);
                content.setTextIsSelectable(true);content.setPadding(dp(16),dp(6),dp(16),dp(6));
                ScrollView scroller=new ScrollView(this);scroller.addView(content);
                new AlertDialog.Builder(this).setTitle("Last game log").setView(scroller)
                    .setPositiveButton("Done",null).show();
                scroller.post(()->scroller.fullScroll(View.FOCUS_DOWN));
            });
        },"ReadLog").start();
    }
    private String readLog(){
        try(RandomAccessFile f=new RandomAccessFile(new File(getFilesDir(),"OpenTM2.log"),"r")){
            byte[] bytes=new byte[(int)Math.min(f.length(),12000)];
            f.seek(f.length()-bytes.length);
            f.readFully(bytes);
            return new String(bytes,StandardCharsets.UTF_8);
        }catch(IOException e){return "No game log available yet.";}
    }
    private boolean ready(){return new File(disc,"game.cue").isFile();}
    private void refresh(){
        busy=false;
        getWindow().clearFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        progress.setVisibility(View.GONE);
        customize.setEnabled(true); choose.setEnabled(true); touch.setEnabled(true); play.setEnabled(true);
        play.setVisibility(ready()?View.VISIBLE:View.GONE);
        boolean launched=new File(getFilesDir(),"OpenTM2.log").isFile();
        choose.setVisibility(ready() && (!launched || new File(getFilesDir(),"ui/setup.txt").exists())?View.GONE:View.VISIBLE);
        log.setVisibility(launched || Build.VERSION.SDK_INT>=30?View.VISIBLE:View.GONE);
        status.setText(ready()?"Disc ready. Hold HIDE or PAD in game to edit touch controls.":
            "Choose the folder with your US PlayStation .cue and all matching .bin tracks. The game imports them once into private app storage.");
    }
    @Override protected void onActivityResult(int request,int result,Intent data){
        super.onActivityResult(request,result,data);
        if(request==7 && result==RESULT_OK && data!=null && data.getData()!=null)prepare(data.getData());
    }
    private void prepare(Uri tree){
        if(closing || busy || releases.downloading)return;
        busy=true;
        releases.label.setEnabled(false);
        customize.setEnabled(false); choose.setEnabled(false); play.setEnabled(false); touch.setEnabled(false);
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        progress.setVisibility(View.VISIBLE);
        status.setText(new File(getFilesDir(),"assets-2").exists()?"Starting OpenTM2…":"Preparing game files…");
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
                    releases.label.setEnabled(true);
                    refresh();
                    if(!foreground)return;
                    startActivity(new Intent(this,GameActivity.class).putExtra("touch",touch.isChecked()));
                    finish();
                });
            }catch(Exception e){
                runOnUiThread(()->{if(closing || isFinishing() || isDestroyed())return;releases.label.setEnabled(true);refresh();status.setText(e.getMessage()==null?"Unable to read this folder. Try local storage.":e.getMessage());});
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
    private long transfer(InputStream in,OutputStream out,long max) throws IOException{
        byte[] buf=new byte[128*1024]; int n; long size=0;
        if(in==null)throw new IOException("Could not open a file in the selected folder.");
        while((n=in.read(buf))!=-1){
            checkOpen();
            if((size+=n)>max)throw new IOException("Disc file is larger than expected.");
            out.write(buf,0,n);
        }
        return size;
    }
    private void importDisc(Uri tree) throws IOException{
        ContentResolver resolver=getContentResolver();
        Map<String,Uri> files=new TreeMap<>(String.CASE_INSENSITIVE_ORDER);
        Uri children=DocumentsContract.buildChildDocumentsUriUsingTree(tree,DocumentsContract.getTreeDocumentId(tree));
        String[] cols={Document.COLUMN_DISPLAY_NAME, Document.COLUMN_DOCUMENT_ID};
        try(Cursor c=resolver.query(children,cols,null,null,null)){
            if(c==null)throw new IOException("Open the disc folder on this device.");
            while(c.moveToNext()){
                checkOpen();
                String name=c.getString(0);
                if(name!=null)files.put(name,DocumentsContract.buildDocumentUriUsingTree(tree,c.getString(1)));
            }
        }
        Uri cue=null;
        for(String n:files.keySet())if(n.toLowerCase(Locale.ROOT).endsWith(".cue")){
            if(cue!=null)throw new IOException("Please select a folder containing only one .cue sheet.");
            cue=files.get(n);
        }
        if(cue==null)throw new IOException("No .cue found. Extract the US PlayStation disc first, then choose its folder.");
        ByteArrayOutputStream buffer=new ByteArrayOutputStream();
        try(InputStream in=resolver.openInputStream(cue)){transfer(in,buffer,1024*1024);}
        String sheet=buffer.toString("UTF-8").replace("\ufeff","");
        Pattern spec=Pattern.compile("(?im)^[ \\t]*FILE[ \\t]+(?:\"([^\"]+)\"|(\\S+))[ \\t]+BINARY[ \\t]*\\r?$");
        Matcher matcher=spec.matcher(sheet);
        StringBuffer normalized=new StringBuffer();
        List<Uri> tracks=new ArrayList<>();
        while(matcher.find()){
            String name=matcher.group(1)!=null?matcher.group(1):matcher.group(2);
            if(!files.containsKey(name))throw new IOException("Missing track: "+name);
            if(tracks.size()>=99)throw new IOException("Too many tracks in this cue sheet.");
            tracks.add(files.get(name));
            matcher.appendReplacement(normalized,"FILE \"track"+tracks.size()+".bin\" BINARY");
        }
        matcher.appendTail(normalized);
        if(tracks.isEmpty() || !sheet.toUpperCase(Locale.ROOT).contains("MODE2/2352"))
            throw new IOException("Select the US PlayStation release of Twisted Metal 2.");
        for(String line:normalized.toString().split("\\R"))
            if(line.trim().toUpperCase(Locale.ROOT).startsWith("FILE") && !line.matches("FILE \"track[0-9]+\\.bin\" BINARY"))
                throw new IOException("Unsupported track format. Use a .cue and its binary tracks.");
        if(!disc.isDirectory() && !disc.mkdirs())throw new IOException("Cannot create the disc directory.");
        // Only an unsuccessful first setup can be re-imported. Invalidate its marker
        // before writing tracks so an interrupted import can never be launched.
        checkOpen();
        Files.deleteIfExists(new File(disc,"game.cue").toPath());
        long remaining=900L*1024*1024;
        for(int i=0;i<tracks.size();i++){
            checkOpen();
            String msg="Importing track "+(i+1)+" of "+tracks.size()+"…";
            runOnUiThread(()->status.setText(msg));
            File track=new File(disc,"track"+(i+1)+".bin");
            try(InputStream in=resolver.openInputStream(tracks.get(i));OutputStream out=new FileOutputStream(track)){
                long size=transfer(in,out,remaining);
                if(size==0 || size%2352!=0)throw new IOException("Incomplete track "+(i+1)+". Check the .bin files.");
                remaining-=size;
            }
            if(i==0){
                try(RandomAccessFile f=new RandomAccessFile(track,"r")){
                    byte[] head=new byte[(int)Math.min(1024*1024,f.length())];
                    f.readFully(head);
                    if(!new String(head,StandardCharsets.ISO_8859_1).contains("SCUS_943.06"))
                        throw new IOException("Wrong disc. Choose Twisted Metal 2 (USA), SCUS-94306.");
                }
            }
        }
        File pending=new File(disc,"import.tmp");
        Files.write(pending.toPath(),normalized.toString().getBytes(StandardCharsets.UTF_8));
        Files.move(pending.toPath(),new File(disc,"game.cue").toPath());
    }
}

