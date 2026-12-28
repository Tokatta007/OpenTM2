package com.badalibi.opentm2;

import android.content.Context;
import android.graphics.*;
import android.widget.TextView;

/** A line of text in the game's letters (Lettering), as large as fits its box. */
final class LetterCell extends TextView {
    private final Lettering letters;
    private final int most;
    private final int[] fill;
    private Bitmap shown;
    private String drawn="";
    LetterCell(Context c,Lettering letters,int most,int[] fill){super(c);this.letters=letters;this.most=most;this.fill=fill;}
    @Override protected void onDraw(Canvas canvas){
        int w=getWidth(),h=getHeight();
        String s=getText().toString();
        if(w<=0 || h<=0)return;
        if(shown==null || shown.getWidth()!=w || shown.getHeight()!=h || !drawn.equals(s)){
            String[] lines=s.split("\n");
            int size=most;
            for(String l:lines)while(size>8 && letters.width(l,size)>w-size/2)size--;
            Lettering.Image dark=new Lettering.Image(w,h),light=new Lettering.Image(w,h);
            java.util.Arrays.fill(dark.px,0xff000000);java.util.Arrays.fill(light.px,0xffffffff);
            int[] caps=letters.caps(size);
            int step=caps[1]*2,top=(h-caps[1]-step*(lines.length-1))/2;
            for(int i=0;i<lines.length;i++){
                int x=(w-letters.width(lines[i],size))/2,y=top+i*step-caps[0];
                letters.draw(dark,lines[i],x,y,size,fill);letters.draw(light,lines[i],x,y,size,fill);
            }
            // see-through where the letters are not: from the same line drawn on black and on white
            for(int i=0;i<dark.px.length;i++){
                int d=dark.px[i],a=255-Math.max(0,(light.px[i]>>8&255)-(d>>8&255));
                dark.px[i]=a==0?0:a<<24|part(d>>16,a)<<16|part(d>>8,a)<<8|part(d,a);
            }
            shown=Bitmap.createBitmap(dark.px,w,h,Bitmap.Config.ARGB_8888);drawn=s;
        }
        canvas.drawBitmap(shown,getScrollX(),getScrollY(),null);
    }
    private static int part(int c,int a){return Math.min(255,(c&255)*255/a);}
}
