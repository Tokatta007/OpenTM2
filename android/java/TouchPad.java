package opentm2.com;

import android.app.Activity;
import android.graphics.*;
import android.util.AtomicFile;
import android.view.*;
import java.io.*;
import java.nio.charset.StandardCharsets;
import org.json.*;

/** Same layout and hit geometry in the editor and the SDL activity. */
final class TouchPad extends View {
    interface Output {
        void buttons(int mask);
        void axes(long packed);
        void edit();
        void shown(boolean on);
    }
    interface Editor {
        void select(int i);
        void dropped();
    }
    static final int TOGGLE=16, LEFT=17, RIGHT=18, GROUP=19;
    static final String[] names={"Select","L3","R3","Start","Up","Right","Down","Left",
        "L2","R2","L1","R1","Triangle","Circle","Cross","Square","Pad toggle","Left stick","Right stick","D-pad"};
    private static final String[] labels={"SELECT","L3","R3","START","▲","▶","▼","◀","L2","R2","L1","R1","△","○","×","□"};
    private static final int WHITE=0xfff8eee0, GOLD=0xffffb55b;
    private static final int[] colors={WHITE,WHITE,WHITE,WHITE,WHITE,WHITE,WHITE,WHITE,
        GOLD,GOLD,GOLD,GOLD,0xff7df1c6,0xffff8e78,0xff7ecaff,0xfff299db};
    static final class Item {
        final RectF rect=new RectF();
        float x=-1,y=-1;
        int size=100;
        boolean hidden,fullRange;
        void reset(){x=y=-1;size=100;hidden=fullRange=false;}
    }
    final Item[] items=new Item[names.length];
    final RectF safe=new RectF();
    final Paint ink=new Paint(Paint.ANTI_ALIAS_FLAG);
    final Output out;
    Editor editor;
    int selected=LEFT;
    float u;
    private final AtomicFile file;
    private boolean visible;
    private int held,drag=-1,toggle=-1;
    private float grabX,grabY,downX,downY;
    private boolean dragging;
    private final Path symbol=new Path();
    private long selectUntil;
    private final Runnable liftSelect=()->publishButtons();
    private void publishButtons(){
        long left=selectUntil-android.os.SystemClock.uptimeMillis();
        removeCallbacks(liftSelect);
        if(left>0 && (held&1)==0)postDelayed(liftSelect,left);
        out.buttons(left>0?held|1:held);
    }
    private final int[] finger={-1,-1};
    private final float[] axis=new float[4];
    private long packed;
    private boolean grouped;
    private final Runnable holdToggle=()->{
        if(toggle!=-1){release();performHapticFeedback(HapticFeedbackConstants.LONG_PRESS);openEditor();}
    };
    /** The controls and PAD hidden, and no controller to bring them back with: holding the screen 3 seconds does (a tap
     *  shows how). With a controller connected the screen stays the game's alone. */
    private boolean holding;
    private final Runnable holdScreen=this::showAgain;
    private void showAgain(){
        if(!holding)return;
        holding=false;
        boolean any=false;
        for(int i=0;i<=RIGHT;i++)if(i!=TOGGLE)any|=!items[i].hidden;
        if(!any)for(Item t:items)t.hidden=false; // (every one hidden in the editor)
        visible=true;out.shown(true);
        performHapticFeedback(HapticFeedbackConstants.LONG_PRESS);
        invalidate();
    }
    private boolean lockedOut(){
        if(!hidden(TOGGLE))return false;
        if(visible)for(int i=0;i<=RIGHT;i++)if(i!=TOGGLE && !items[i].hidden)return false;
        for(int id:InputDevice.getDeviceIds()){
            InputDevice d=InputDevice.getDevice(id);
            if(d!=null && !d.isVirtual() && ((d.getSources()&InputDevice.SOURCE_GAMEPAD)==InputDevice.SOURCE_GAMEPAD ||
                    (d.getSources()&InputDevice.SOURCE_JOYSTICK)==InputDevice.SOURCE_JOYSTICK))return false;
        }
        return true;
    }
    private boolean holdTouch(int action){
        if(action==MotionEvent.ACTION_DOWN && lockedOut()){holding=true;postDelayed(holdScreen,3000);return true;}
        if(!holding)return false;
        if(action==MotionEvent.ACTION_UP || action==MotionEvent.ACTION_CANCEL){
            holding=false;removeCallbacks(holdScreen);
            if(action==MotionEvent.ACTION_UP)
                android.widget.Toast.makeText(getContext(),"Hold to show touch controls",android.widget.Toast.LENGTH_SHORT).show();
        }
        return true;
    }
    private void openEditor(){if(out!=null)out.edit();}
    static void useFullDisplay(Window window){
        WindowManager.LayoutParams p=window.getAttributes();
        if(android.os.Build.VERSION.SDK_INT>=30){
            window.setDecorFitsSystemWindows(false);
            p.layoutInDisplayCutoutMode=WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_ALWAYS;
        }else{
            p.layoutInDisplayCutoutMode=WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_SHORT_EDGES;
        }
        window.setAttributes(p);
    }
    TouchPad(Activity a,boolean on,Output output){
        super(a);visible=on;out=output;
        setFocusable(false);setClickable(true);
        setContentDescription("Touch controller");
        ink.setTextAlign(Paint.Align.CENTER);ink.setTypeface(Typeface.DEFAULT_BOLD);
        file=new AtomicFile(new File(a.getFilesDir(),"pad-layout.json"));
        for(int i=0;i<items.length;i++)items[i]=new Item();
        load();
    }
    void reload(){release();load();arrange();}
    private void load(){
        for(Item t:items)t.reset();
        try{restore(new String(file.readFully(),StandardCharsets.UTF_8));}
        catch(IOException | JSONException e){for(Item t:items)t.reset();}
    }
    void restore(String data)throws JSONException{
        JSONArray a=new JSONArray(data);
        for(int i=0;i<items.length;i++){
            JSONArray row=a.getJSONArray(i);Item t=items[i];
            float x=(float)row.getDouble(0),y=(float)row.getDouble(1);
            if(x>=0&&x<=1&&y>=0&&y<=1){t.x=x;t.y=y;}else t.x=t.y=-1;
            t.size=Math.max(50,Math.min(200,row.getInt(2)));
            t.hidden=row.getBoolean(3);
            // Four-field rows were saved relative to the old padded area.
            t.fullRange=t.x>=0 && row.optBoolean(4,false);
        }
        arrange();
    }
    String encode()throws JSONException{
        JSONArray a=new JSONArray();
        for(Item t:items)a.put(new JSONArray().put(t.x).put(t.y).put(t.size).put(t.hidden).put(t.fullRange));
        return a.toString();
    }
    boolean save(){
        FileOutputStream stream=null;
        try{
            byte[] data=encode().getBytes(StandardCharsets.UTF_8);
            stream=file.startWrite();stream.write(data);file.finishWrite(stream);
            return true;
        }catch(IOException | JSONException e){if(stream!=null)file.failWrite(stream);return false;}
    }
    boolean hidden(int i){
        if(i==GROUP)return items[4].hidden && items[5].hidden && items[6].hidden && items[7].hidden;
        return items[i].hidden;
    }
    void toggleHidden(){
        boolean hide=!hidden(selected);
        if(selected==GROUP)for(int i=4;i<=7;i++)items[i].hidden=hide;
        else items[selected].hidden=hide;
        arrange();
    }
    void reset(boolean all){
        for(int i=0;i<items.length;i++)
            if(all || i==selected || (selected==GROUP && i>=4 && i<=7))items[i].reset();
        arrange();
    }
    @Override protected void onSizeChanged(int w,int h,int oldW,int oldH){release();arrange();}
    @Override public WindowInsets onApplyWindowInsets(WindowInsets in){
        post(this::arrange);return super.onApplyWindowInsets(in);
    }
    static float clamp(float f,float min,float max){return Math.max(min,Math.min(max,f));}
    private void box(int i,float x,float y,float w,float h){
        Item t=items[i];
        float rx=w*u*t.size/200f,ry=h*u*t.size/200f;
        if(t.fullRange){
            // 0 and 1 anchor the outer edges, including after a size change.
            x=rx+t.x*(getWidth()-2*rx);
            y=ry+t.y*(getHeight()-2*ry);
        }else if(i>=4 && i<=7 && t.x<0 && items[GROUP].fullRange){
            // A grouped arrow follows the D-pad even outside the default margins.
            x=clamp(x,rx,getWidth()-rx);
            y=clamp(y,ry,getHeight()-ry);
        }else{
            if(t.x>=0){x=safe.left+t.x*safe.width();y=safe.top+t.y*safe.height();}
            x=clamp(x,safe.left+rx,safe.right-rx);
            y=clamp(y,safe.top+ry,safe.bottom-ry);
        }
        t.rect.set(x-rx,y-ry,x+rx,y+ry);
    }
    void arrange(){
        if(getWidth()==0||getHeight()==0)return;
        float d=getResources().getDisplayMetrics().density;
        float side=12*d,top=6*d,bottom=8*d;
        WindowInsets in=getRootWindowInsets();
        if(in!=null && in.getDisplayCutout()!=null){
            DisplayCutout c=in.getDisplayCutout();
            side+=Math.max(c.getSafeInsetLeft(),c.getSafeInsetRight());
            top+=c.getSafeInsetTop(); bottom+=c.getSafeInsetBottom();
        }
        // Keep defaults, legacy positions and editor tools clear of the camera.
        // Never use these insets to limit a user's drag.
        safe.set(side,top,getWidth()-side,getHeight()-bottom);
        u=Math.max(1,Math.min(Math.min(safe.width()/13.5f,safe.height()/7.0f),74*d));
        float l=safe.left+1.8f*u,r=safe.right-1.8f*u,b=safe.bottom,m=safe.centerX();
        // DualShock layout. Both thumbs rest below and inside the button clusters.
        box(LEFT,l+2.47f*u,b-1.48f*u,2.78f,2.78f);
        box(RIGHT,r-2.47f*u,b-1.48f*u,2.78f,2.78f);
        box(GROUP,l,b-3.40f*u,3.06f,3.06f);
        RectF g=items[GROUP].rect;
        float x=g.centerX(),y=g.centerY(),step=g.width()/3f,a=step/u;
        box(4,x,y-step,a,a);box(5,x+step,y,a,a);
        box(6,x,y+step,a,a);box(7,x-step,y,a,a);
        grouped=true;
        for(int i=4;i<=7;i++)if(items[i].x>=0 || items[i].size!=100)grouped=false;
        y=b-3.40f*u;
        box(12,r,y-1.10f*u,1.08f,1.08f);box(13,r+1.10f*u,y,1.08f,1.08f);
        box(14,r,y+1.10f*u,1.08f,1.08f);box(15,r-1.10f*u,y,1.08f,1.08f);
        y=b-6.52f*u;
        box(8,l,y,2.26f,.84f);box(10,l,y+.93f*u,2.26f,.84f);
        box(9,r,y,2.26f,.84f);box(11,r,y+.93f*u,2.26f,.84f);
        // (along the top beside HIDE: in the middle they stood on the road and on the menus)
        box(0,m-1.72f*u,safe.top+.52f*u,1.7f,.85f);box(3,m+1.72f*u,safe.top+.52f*u,1.7f,.85f);
        box(1,l,b-.76f*u,1.02f,.92f);box(2,r,b-.76f*u,1.02f,.92f);
        box(TOGGLE,m,safe.top+.52f*u,1.53f,.85f);
        invalidate();
    }
    private void drawItem(Canvas c,int i){
        Item t=items[i];RectF r=t.rect;
        boolean chosen=editor!=null && (selected==i || (selected==GROUP && i>=4 && i<=7));
        if(t.hidden && !chosen)return;
        boolean down=(held&(1<<i))!=0;
        boolean stick=i>=LEFT;
        int accent=0xffe3edf7;
        boolean dim=editor==null && !down && !(stick && finger[i-LEFT]>=0);
        float scale=r.height(),radius=stick || (i>=12 && i<=15)?scale/2:.17f*scale;
        ink.setStyle(Paint.Style.FILL);
        ink.setColor(t.hidden?0x351a1e26:down?0xb5ecf1ff:chosen?0x963c291d:dim?0x42070c12:0x85070c12);
        c.drawRoundRect(r,radius,radius,ink);
        ink.setStyle(Paint.Style.STROKE);ink.setStrokeWidth(chosen?.052f*u:.027f*u);
        ink.setColor(t.hidden?0x70ff8552:chosen?0xffff934c:down?WHITE:dim?0x56e1e8f5:0x82fff4da);
        c.drawRoundRect(r,radius,radius,ink);
        float x=r.centerX(),y=r.centerY();
        ink.setStyle(Paint.Style.FILL);
        if(stick){
            int k=i-LEFT;
            float q=scale*.31f;
            ink.setColor(t.hidden?0x33465763:finger[k]<0?0x56394450:0xbde3edf7);
            x+=axis[k*2]*q;y+=axis[k*2+1]*q;
            c.drawCircle(x,y,scale*.185f,ink);
            ink.setStyle(Paint.Style.STROKE);ink.setStrokeWidth(.03f*u);ink.setColor(dim?0x78e3edf7:accent);
            c.drawCircle(x,y,scale*.185f,ink);ink.setStyle(Paint.Style.FILL);
        }
        String label=stick?(i==LEFT?"L":"R"):i==TOGGLE?(visible?"HIDE":"PAD"):labels[i];
        ink.setColor(t.hidden?0x779eaaaf:down || (stick && finger[i-LEFT]>=0)?0xff191819:
                     stick?accent:i==TOGGLE || (i>=8 && i<12)?WHITE:colors[i]);
        if(dim)ink.setAlpha(i>=12 && i<16?194:158);
        ink.setTextSize(scale*(stick?.14f:i>=12 && i<16?.57f:i>=4 && i<=7?.43f:
                         i==0 || i==3 || i==TOGGLE?.26f:.33f));
        if(i>=12 && i<=15){
            float h=scale*.218f;
            ink.setStyle(Paint.Style.STROKE);ink.setStrokeWidth(.054f*scale);
            if(i==12){
                symbol.rewind();symbol.moveTo(x,y-h*1.16f);symbol.lineTo(x+h*1.13f,y+h*.85f);
                symbol.lineTo(x-h*1.13f,y+h*.85f);symbol.close();c.drawPath(symbol,ink);
            }else if(i==13)c.drawCircle(x,y,h,ink);
            else if(i==14){c.drawLine(x-h,y-h,x+h,y+h,ink);c.drawLine(x+h,y-h,x-h,y+h,ink);}
            else c.drawRect(x-h,y-h,x+h,y+h,ink);
            ink.setStyle(Paint.Style.FILL);
        }else c.drawText(label,x,y-(ink.descent()+ink.ascent())/2,ink);
        if(t.hidden){ink.setColor(0xffff7543);ink.setStrokeWidth(.04f*u);c.drawLine(r.left,r.bottom,r.right,r.top,ink);}
    }
    @Override protected void onDraw(Canvas c){
        if(u<=0)return;
        if(editor!=null){
            ink.setColor(0x102ec4ff);ink.setStrokeWidth(1);
            for(float x=safe.centerX()%u;x<getWidth();x+=u)c.drawLine(x,0,x,getHeight(),ink);
            for(float y=safe.centerY()%u;y<getHeight();y+=u)c.drawLine(0,y,getWidth(),y,ink);
        }
        if(visible){
            if(grouped && !hidden(GROUP)){
                RectF g=items[GROUP].rect;ink.setColor(0x20040508);
                c.drawCircle(g.centerX(),g.centerY(),g.width()/2,ink);
            }
            for(int i=RIGHT;i>=0;i--)if(i!=TOGGLE && (editor==null||i!=selected))drawItem(c,i);
        }
        if(editor==null || selected!=TOGGLE)drawItem(c,TOGGLE);
        if(editor!=null && selected!=GROUP)drawItem(c,selected);
    }
    private boolean inside(int i,float x,float y){
        RectF r=items[i].rect;
        if(!r.contains(x,y))return false;
        if(i<LEFT)return true;
        float dx=x-r.centerX(),dy=y-r.centerY();
        return dx*dx+dy*dy<=r.width()*r.width()*.25f;
    }
    private int pick(float x,float y){
        if(editor!=null && selected!=GROUP && !hidden(selected) && inside(selected,x,y))return selected;
        if(!hidden(TOGGLE) && inside(TOGGLE,x,y))return TOGGLE;
        for(int i=0;i<=RIGHT;i++)if(i!=TOGGLE && !hidden(i) && inside(i,x,y))return i;
        return -1;
    }
    private int buttonsAt(float x,float y){
        int i=pick(x,y);
        if(i>=0 && (i<4 || i>7))return i<16?1<<i:0;
        if(grouped){
            RectF g=items[GROUP].rect;
            float dx=(x-g.centerX())*3/g.width(),dy=(y-g.centerY())*3/g.width(),r=dx*dx+dy*dy;
            if(r<2.56f){
                int bits=0;
                if(r<.065f)return 0;
                int h=dx<0?7:5,v=dy<0?4:6;
                if(!hidden(h) && Math.abs(dx)>.43f*Math.abs(dy))bits|=1<<h;
                if(!hidden(v) && Math.abs(dy)>.43f*Math.abs(dx))bits|=1<<v;
                return bits;
            }
        }
        return i<0?0:1<<i;
    }
    private float placement(float center,float extent,float screen){
        float travel=screen-extent;
        if(travel<=0)return .5f;
        float offset=center-extent*.5f;
        float snap=Math.min(travel*.05f,4*getResources().getDisplayMetrics().density);
        if(offset<=snap)return 0;
        if(offset>=travel-snap)return 1;
        return offset/travel;
    }
    private void moveControl(float x,float y){
        if(!dragging && Math.hypot(x-downX,y-downY)<
                ViewConfiguration.get(getContext()).getScaledTouchSlop())return;
        dragging=true;
        Item t=items[selected];
        t.x=placement(x-grabX,t.rect.width(),getWidth());
        t.y=placement(y-grabY,t.rect.height(),getHeight());
        t.fullRange=true;
        arrange();
    }
    private boolean editTouch(MotionEvent e){
        int action=e.getActionMasked();
        if(action==MotionEvent.ACTION_DOWN){
            float x=e.getX(),y=e.getY();
            int i=pick(x,y);
            if(grouped && inside(GROUP,x,y) && !hidden(GROUP) &&
               (i<0 || (i>=4 && i<=7 && selected==GROUP)))i=GROUP;
            if(i<0)return true;
            drag=e.getPointerId(0);
            downX=x;downY=y;dragging=false;
            grabX=x-items[i].rect.centerX();grabY=y-items[i].rect.centerY();
            editor.select(i);invalidate();
        }else if(action==MotionEvent.ACTION_MOVE && drag!=-1){
            int k=e.findPointerIndex(drag);
            if(k>=0)moveControl(e.getX(k),e.getY(k));
        }else if(action==MotionEvent.ACTION_CANCEL || ((action==MotionEvent.ACTION_UP ||
                 action==MotionEvent.ACTION_POINTER_UP) && drag==e.getPointerId(e.getActionIndex()))){
            if(action!=MotionEvent.ACTION_CANCEL && dragging){
                int k=e.getActionIndex();
                moveControl(e.getX(k),e.getY(k));
            }
            drag=-1;editor.dropped();
        }
        return true;
    }
    private void updateStick(int k,float x,float y){
        RectF r=items[LEFT+k].rect;
        float dx=x-r.centerX(),dy=y-r.centerY();
        float dist=(float)Math.sqrt(dx*dx+dy*dy);
        float q=Math.max(dist,r.width()*.31f);
        axis[k*2]=dx/q;axis[k*2+1]=dy/q;
    }
    @Override public boolean onTouchEvent(MotionEvent e){
        if(editor!=null)return editTouch(e);
        int a=e.getActionMasked(),idx=e.getActionIndex();
        if(holdTouch(a))return true;
        if(a==MotionEvent.ACTION_CANCEL){release();return true;}
        if(a==MotionEvent.ACTION_DOWN && !hidden(TOGGLE) && inside(TOGGLE,e.getX(),e.getY())){
            release();toggle=e.getPointerId(0);postDelayed(holdToggle,550);return true;
        }
        if(toggle!=-1){
            if(a==MotionEvent.ACTION_UP || a==MotionEvent.ACTION_POINTER_DOWN){
                if(a==MotionEvent.ACTION_UP && inside(TOGGLE,e.getX(),e.getY())){visible=!visible;out.shown(visible);}
                release();
            }
            return true;
        }
        if(!visible)return false;
        if(a==MotionEvent.ACTION_DOWN || a==MotionEvent.ACTION_POINTER_DOWN){
            int i=pick(e.getX(idx),e.getY(idx));
            if(i>=LEFT && finger[i-LEFT]==-1)finger[i-LEFT]=e.getPointerId(idx);
        }
        int bits=0;
        for(int j=0;j<e.getPointerCount();j++){
            int id=e.getPointerId(j);
            int k=id==finger[0]?0:id==finger[1]?1:-1;
            if((a==MotionEvent.ACTION_UP || a==MotionEvent.ACTION_POINTER_UP) && j==idx){
                if(k!=-1){finger[k]=-1;axis[k*2]=axis[k*2+1]=0;}
                continue;
            }
            if(k!=-1)updateStick(k,e.getX(j),e.getY(j));
            else bits|=buttonsAt(e.getX(j),e.getY(j));
        }
        long sample=0;
        for(int j=0;j<4;j++)sample|=(Math.round(axis[j]*32767)&65535L)<<(16*j);
        if(sample!=packed){packed=sample;out.axes(sample);invalidate();}
        if(bits!=held){
            if((bits&1)!=0 && (held&1)==0)selectUntil=android.os.SystemClock.uptimeMillis()+85;
            held=bits;publishButtons();invalidate();
        }
        if(a!=MotionEvent.ACTION_MOVE)invalidate();
        return true;
    }
    void release(){
        removeCallbacks(liftSelect);selectUntil=0;
        removeCallbacks(holdToggle);
        removeCallbacks(holdScreen);holding=false;
        held=0;packed=0;drag=toggle=finger[0]=finger[1]=-1;
        java.util.Arrays.fill(axis,0f);
        if(out!=null)out.buttons(-1);
        invalidate();
    }
}
