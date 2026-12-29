package opentm2.com;

import android.content.Context;
import android.graphics.*;
import android.view.*;
import java.io.*;
import java.util.List;

/** Shows MenuArt's screens: touch, a controller, or a keyboard picks a row. */
final class MenuView extends View {
    interface Picked{void row(int id);}
    private final MenuArt art;
    private final Picked picked;
    private MenuArt.Screen screen=new MenuArt.Screen();
    private Lettering.Image picture;
    private Bitmap shown;
    private boolean stale=true;
    private int pressed=-1;
    private final Rect to=new Rect();
    MenuView(Context c,Picked picked)throws IOException{
        super(c);this.picked=picked;
        try(InputStream in=c.getAssets().open("runtime/fonts/flexure.atlas")){art=new MenuArt(new Lettering(in));}
        setFocusable(true);setFocusableInTouchMode(true);setDefaultFocusHighlightEnabled(false);
        setContentDescription("OpenTM2 menu");
    }
    void pictures(File ui){art.pictures(ui);redraw();}
    /** A new screen; the selection stays on the same row when that row is still there. */
    void show(MenuArt.Screen s){
        List<MenuArt.Row> before=screen.all(),now=s.all();
        int id=screen.selected<before.size()?before.get(screen.selected).id:-1;
        if(!screen.rows.isEmpty() && s.title.equals(screen.title))for(int i=0;i<now.size();i++)if(now.get(i).id==id)s.selected=i;
        screen=s;pressed=-1;redraw();
    }
    MenuArt.Screen screen(){return screen;}
    private void redraw(){stale=true;invalidate();}
    @Override protected void onSizeChanged(int w,int h,int ow,int oh){picture=null;redraw();}
    @Override public WindowInsets onApplyWindowInsets(WindowInsets in){redraw();return super.onApplyWindowInsets(in);}
    @Override protected void onDraw(Canvas c){
        int w=getWidth(),h=getHeight();
        if(w<=0 || h<=0)return;
        float k=Math.min(1f,1080f/h); // (1080 lines at most: drawn by the processor)
        if(picture==null){
            picture=new Lettering.Image(Math.max(1,Math.round(w*k)),Math.max(1,Math.round(h*k)));
            shown=Bitmap.createBitmap(picture.w,picture.h,Bitmap.Config.ARGB_8888);
            stale=true;
        }
        if(stale){
            int right=0,bottom=0;
            WindowInsets in=getRootWindowInsets();
            if(in!=null && in.getDisplayCutout()!=null){
                right=in.getDisplayCutout().getSafeInsetRight();bottom=in.getDisplayCutout().getSafeInsetBottom();
            }
            art.draw(picture,screen,Math.round(right*k),Math.round(bottom*k));
            shown.setPixels(picture.px,0,picture.w,0,0,picture.w,picture.h);
            stale=false;
        }
        to.set(0,0,w,h);c.drawBitmap(shown,null,to,null);
    }
    private int at(MotionEvent e){
        if(picture==null)return -1;
        float x=e.getX()*picture.w/getWidth(),y=e.getY()*picture.h/getHeight();
        List<MenuArt.Row> rows=screen.all();
        float more=picture.h/720f*30; // (wider than the letters: a finger's room)
        for(int i=0;i<rows.size();i++){
            MenuArt.Row r=rows.get(i);
            if(x>=r.left-more && x<r.right+more && y>=r.top && y<r.bottom)return i;
        }
        return -1;
    }
    private void select(int i){if(i!=screen.selected){screen.selected=i;redraw();}}
    @Override public boolean onTouchEvent(MotionEvent e){
        int a=e.getActionMasked();
        if(a==MotionEvent.ACTION_DOWN){pressed=at(e);if(pressed>=0)select(pressed);}
        else if(a==MotionEvent.ACTION_CANCEL)pressed=-1;
        else if(a==MotionEvent.ACTION_UP){
            int was=pressed;pressed=-1;
            if(was>=0 && at(e)==was){performClick();pick();}
        }
        return true;
    }
    @Override public boolean performClick(){super.performClick();return true;}
    private void pick(){
        List<MenuArt.Row> rows=screen.all();
        if(screen.selected<rows.size())picked.row(rows.get(screen.selected).id);
    }
    @Override public boolean onKeyDown(int key,KeyEvent e){
        int n=screen.all().size();
        if(n==0)return super.onKeyDown(key,e);
        switch(key){
            case KeyEvent.KEYCODE_DPAD_UP:case KeyEvent.KEYCODE_DPAD_LEFT:case KeyEvent.KEYCODE_W:select((screen.selected+n-1)%n);return true;
            case KeyEvent.KEYCODE_DPAD_DOWN:case KeyEvent.KEYCODE_DPAD_RIGHT:case KeyEvent.KEYCODE_S:select((screen.selected+1)%n);return true;
            case KeyEvent.KEYCODE_BUTTON_A:case KeyEvent.KEYCODE_BUTTON_START:case KeyEvent.KEYCODE_DPAD_CENTER:
            case KeyEvent.KEYCODE_ENTER:case KeyEvent.KEYCODE_NUMPAD_ENTER:case KeyEvent.KEYCODE_SPACE:
                if(e.getRepeatCount()==0)pick();
                return true;
            default:return super.onKeyDown(key,e);
        }
    }
}
