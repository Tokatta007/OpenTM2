package com.badalibi.opentm2;

import android.app.*;
import android.content.res.ColorStateList;
import android.graphics.*;
import android.graphics.drawable.*;
import android.os.Bundle;
import android.view.*;
import android.widget.*;
import org.json.JSONException;

public final class LayoutActivity extends Activity implements TouchPad.Editor {
    private TouchPad pad;
    private LinearLayout tools;
    private TextView control,visibility,percent,dock,hint;
    private SeekBar size;
    private boolean bottom;
    private Lettering letters;
    private String original;
    private int dp(int n){return Math.round(n*getResources().getDisplayMetrics().density);}
    private GradientDrawable shape(int color,int radius){
        GradientDrawable bg=new GradientDrawable();
        bg.setCornerRadius(dp(radius));bg.setColor(color);return bg;
    }
    private TextView cell(String text,float weight,boolean primary,View.OnClickListener onClick){
        TextView t=new LetterCell(this,letters,dp(18),primary?Lettering.ORANGE:Lettering.WHITE);
        t.setText(text);
        if(onClick!=null){
            t.setOnClickListener(onClick);t.setFocusable(true);
            GradientDrawable box=shape(0xff0b0807,0);box.setStroke(dp(1),primary?0xffd67b29:0xff6b4a30);
            t.setBackground(new RippleDrawable(ColorStateList.valueOf(0x55ffb060),box,null));
        }
        LinearLayout.LayoutParams lp=new LinearLayout.LayoutParams(0,dp(44),weight);
        lp.leftMargin=dp(2);lp.rightMargin=dp(2);tools.addView(t,lp);
        return t;
    }
    private void immersive(){
        getWindow().getDecorView().setSystemUiVisibility(View.SYSTEM_UI_FLAG_FULLSCREEN|
            View.SYSTEM_UI_FLAG_HIDE_NAVIGATION|View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY|
            View.SYSTEM_UI_FLAG_LAYOUT_STABLE|View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION|
            View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN);
    }
    @Override public void onWindowFocusChanged(boolean focus){
        super.onWindowFocusChanged(focus);if(focus)immersive();
    }
    @Override protected void onCreate(Bundle saved){
        super.onCreate(saved);TouchPad.useFullDisplay(getWindow());immersive();
        MenuArt art;
        try(java.io.InputStream in=getAssets().open("runtime/fonts/flexure.atlas")){letters=new Lettering(in);}
        catch(java.io.IOException e){throw new IllegalStateException(e);} // (the package's own file)
        art=new MenuArt(letters);art.pictures(new java.io.File(getFilesDir(),"ui"));
        FrameLayout root=new FrameLayout(this);
        Lettering.Image glass=new Lettering.Image(1280,576);
        art.background(glass,false);
        android.widget.ImageView back=new android.widget.ImageView(this);
        back.setScaleType(android.widget.ImageView.ScaleType.CENTER_CROP);
        back.setImageBitmap(Bitmap.createBitmap(glass.px,glass.w,glass.h,Bitmap.Config.ARGB_8888));
        root.addView(back,new FrameLayout.LayoutParams(-1,-1));
        pad=new TouchPad(this,true,null);pad.editor=this;
        root.addView(pad,new FrameLayout.LayoutParams(-1,-1));
        try{
            original=pad.encode();
            if(saved!=null)pad.restore(saved.getString("draft",original));
        }catch(JSONException e){pad.reset(true);}
        hint=new LetterCell(this,letters,dp(17),Lettering.PLAIN);
        hint.setText("Drag a control to move it\nTap its name to find hidden controls");
        FrameLayout.LayoutParams hp=new FrameLayout.LayoutParams(dp(420),dp(60),Gravity.CENTER);
        hp.bottomMargin=dp(62);root.addView(hint,hp);
        tools=new LinearLayout(this);tools.setGravity(Gravity.CENTER_VERTICAL);
        tools.setPadding(dp(4),dp(4),dp(4),dp(4));
        GradientDrawable panel=shape(0xf00b0807,0);panel.setStroke(dp(1),0xffd67b29);
        tools.setBackground(panel);tools.setElevation(dp(6));tools.setClickable(true);
        tools.setMotionEventSplittingEnabled(false);
        root.setMotionEventSplittingEnabled(false);
        root.addView(tools,new FrameLayout.LayoutParams(-1,-2,Gravity.TOP|Gravity.CENTER_HORIZONTAL));
        dock=cell("",1.1f,false,v->{bottom=!bottom;positionTools();});
        control=cell("",2.00f,false,v->picker());
        control.setContentDescription("Choose a control, including hidden controls");
        size=new SeekBar(this);
        size.setContentDescription("Control size");
        size.setMax(150);
        size.setProgressTintList(ColorStateList.valueOf(0xffec7612));
        size.setThumbTintList(ColorStateList.valueOf(0xffffce46));
        size.setPadding(dp(12),0,dp(12),0);
        tools.addView(size,new LinearLayout.LayoutParams(0,dp(46),2.65f));
        percent=cell("",.88f,false,null);
        visibility=cell("",1.06f,false,v->{pad.toggleHidden();refresh();});
        cell("Reset",1.1f,false,v->resetMenu());
        cell("Cancel",1.16f,false,v->onBackPressed());
        cell("Save",1.05f,true,v->{
            if(!pad.save()){Toast.makeText(this,"Unable to save controls",Toast.LENGTH_SHORT).show();return;}
            setResult(RESULT_OK);finish();
        });
        size.setOnSeekBarChangeListener(new SeekBar.OnSeekBarChangeListener(){
            public void onProgressChanged(SeekBar b,int n,boolean user){
                if(!user)return;
                hint.setVisibility(View.GONE);
                pad.items[pad.selected].size=n+50;
                percent.setText((n+50)+"%");pad.arrange();
            }
            public void onStartTrackingTouch(SeekBar b){}
            public void onStopTrackingTouch(SeekBar b){dropped();}
        });
        pad.addOnLayoutChangeListener((v,l,t,r,b,ol,ot,or,ob)->{
            if(l!=ol || t!=ot || r!=or || b!=ob)positionTools();
        });
        setContentView(root);
        if(saved!=null){bottom=saved.getBoolean("bottom");pad.selected=saved.getInt("selected",TouchPad.LEFT);}
        refresh();positionTools();
    }
    @Override protected void onSaveInstanceState(Bundle state){
        super.onSaveInstanceState(state);
        try{state.putString("draft",pad.encode());}catch(JSONException ignored){}
        state.putInt("selected",pad.selected);state.putBoolean("bottom",bottom);
    }
    private void positionTools(){
        FrameLayout.LayoutParams lp=(FrameLayout.LayoutParams)tools.getLayoutParams();
        lp.gravity=Gravity.CENTER_HORIZONTAL|(bottom?Gravity.BOTTOM:Gravity.TOP);
        lp.width=pad.safe.width()>0?Math.min(dp(800),(int)pad.safe.width()):-1;
        lp.topMargin=(int)pad.safe.top;
        lp.bottomMargin=Math.max(0,(int)(pad.getHeight()-pad.safe.bottom));
        tools.setLayoutParams(lp);
        dock.setText(bottom?"To top":"To bottom");
        dock.setContentDescription(bottom?"Move toolbar to top":"Move toolbar to bottom");
    }
    private void picker(){
        String[] choices=TouchPad.names.clone();
        for(int i=0;i<choices.length;i++)if(pad.hidden(i))choices[i]+=" (hidden)";
        new AlertDialog.Builder(this,android.R.style.Theme_Material_Dialog_Alert).setTitle("Choose control")
            .setSingleChoiceItems(choices,pad.selected,(dialog,i)->{
                dialog.dismiss();select(i);dropped();
            }).setNegativeButton("Cancel",null).show();
    }
    private void resetMenu(){
        new AlertDialog.Builder(this,android.R.style.Theme_Material_Dialog_Alert).setTitle("Restore defaults")
            .setItems(new String[]{"Reset "+TouchPad.names[pad.selected],"Reset all controls"},(dialog,i)->{
                pad.reset(i==1);refresh();dropped();
            }).setNegativeButton("Cancel",null).show();
    }
    @Override public void select(int i){
        pad.selected=i;hint.setVisibility(View.GONE);refresh();
    }
    @Override public void dropped(){
        RectF r=pad.items[pad.selected].rect;
        if(r.intersects(tools.getLeft(),tools.getTop(),tools.getRight(),tools.getBottom())){
            bottom=r.centerY()<pad.getHeight()/2f;positionTools();
        }
    }
    private void refresh(){
        int i=pad.selected;
        control.setText(TouchPad.names[i]);
        size.setProgress(pad.items[i].size-50);percent.setText(pad.items[i].size+"%");
        visibility.setText(pad.hidden(i)?"Show":"Hide");pad.invalidate();
    }
    @Override public void onBackPressed(){
        try{if(original.equals(pad.encode())){finish();return;}}catch(JSONException ignored){}
        new AlertDialog.Builder(this,android.R.style.Theme_Material_Dialog_Alert).setTitle("Discard changes?")
            .setPositiveButton("Discard",(d,w)->finish()).setNegativeButton("Keep editing",null).show();
    }
}
