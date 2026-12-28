package com.badalibi.opentm2;

import java.io.*;
import java.util.*;

/** The menu before the game: its screens, laid out and drawn. 720 units tall, as wide as the screen, everything centered
 *  but Quit. Plain Java, no Android classes (android/preview draws the same pictures on a PC). */
final class MenuArt {
    static final int PLAY=1,UPDATE=2,TOUCH=3,REPORT=4,DISC=5,CANCEL=6,QUIT=7;
    static final class Row {
        final int id;final String label;String side="",hint="";
        int left,top,right,bottom; // in picture pixels, once drawn
        Row(int id,String label,String hint){this.id=id;this.label=label;this.hint=hint;}
    }
    /** What to show. */
    static final class Screen {
        String version="",title="";
        final List<String> lines=new ArrayList<>(),notes=new ArrayList<>();
        final List<Row> rows=new ArrayList<>();
        int percent=-1;       // a progress bar, 0-100
        boolean quit=true,setup; // setup: the plain copper background (the glass is made from the player's disc)
        int selected;
        /** Every row in order, Quit last. */
        List<Row> all(){
            List<Row> a=new ArrayList<>(rows);
            if(quit)a.add(quitRow);
            return a;
        }
        final Row quitRow=new Row(QUIT,"QUIT","Close OpenTM2.");
    }
    private final Lettering text;
    private Lettering.Image glass,bar,backdrop;
    private boolean backdropSetup;
    MenuArt(Lettering text){this.text=text;}
    /** The pictures the game makes from the player's disc (ui/glass.bmp, ui/bar.bmp), when they are there. */
    void pictures(File ui){
        glass=bmp(new File(ui,"glass.bmp"));bar=bmp(new File(ui,"bar.bmp"));backdrop=null;
    }
    private static Lettering.Image bmp(File f){
        try(DataInputStream in=new DataInputStream(new BufferedInputStream(new FileInputStream(f)))){
            byte[] h=new byte[54];in.readFully(h);
            int off=le(h,10),w=le(h,18),t=le(h,22),bits=(h[28]&255),tall=Math.abs(t);
            if(h[0]!='B' || h[1]!='M' || bits!=24 || w<1 || w>4096 || tall<1 || tall>4096)return null;
            for(int skip=off-54;skip>0;skip--)in.readByte();
            Lettering.Image m=new Lettering.Image(w,tall);
            byte[] row=new byte[(w*3+3)/4*4];
            for(int y=0;y<tall;y++){
                in.readFully(row);
                int at=(t<0?y:tall-1-y)*w;
                for(int x=0;x<w;x++)m.px[at+x]=0xff000000|(row[x*3+2]&255)<<16|(row[x*3+1]&255)<<8|(row[x*3]&255);
            }
            return m;
        }catch(IOException e){return null;}
    }
    private static int le(byte[] b,int i){return b[i]&255|(b[i+1]&255)<<8|(b[i+2]&255)<<16|(b[i+3]&255)<<24;}
    private static int sample(Lettering.Image m,float u,float v){
        int x=(int)Math.floor(u),y=(int)Math.floor(v);float fx=u-x,fy=v-y;
        int x1=Math.min(m.w-1,Math.max(0,x+1)),y1=Math.min(m.h-1,Math.max(0,y+1));
        x=Math.min(m.w-1,Math.max(0,x));y=Math.min(m.h-1,Math.max(0,y));
        return Lettering.mix(Lettering.mix(m.px[y*m.w+x],m.px[y*m.w+x1],fx),Lettering.mix(m.px[y1*m.w+x],m.px[y1*m.w+x1],fx),fy);
    }
    private void background(Lettering.Image out,boolean setup){
        boolean copper=setup || glass==null;
        if(backdrop==null || backdrop.w!=out.w || backdrop.h!=out.h || backdropSetup!=copper){
            backdrop=new Lettering.Image(out.w,out.h);backdropSetup=copper;
            float k=copper?1:glass.h/(float)out.h,wide=copper?1:glass.w/k,left=(out.w-wide)/2;
            for(int y=0;y<out.h;y++)for(int x=0;x<out.w;x++){
                int c;
                if(copper){ // a copper glow from the top
                    double dx=(x/(double)out.w-0.5)/0.72,dy=(y/(double)out.h+0.1)/1.1,d=Math.sqrt(dx*dx+dy*dy)/0.68;
                    c=Lettering.mix(0x0e0e12,0xd67b29,(float)(0.28*Math.max(0,1-d)));
                }else{ // the glass in the middle, fading into copies of it at the sides
                    c=0;float step=wide*0.646f;
                    for(int layer=3;layer>=0;layer--)for(int side=layer==0?1:-1;side<=1;side+=2){
                        float u=(x-left-side*layer*step)/wide;
                        if(u<0 || u>=1)continue;
                        c=Lettering.mix(c,sample(glass,u*wide*k,y*k),Math.min(1,Math.min(u/0.14f,(1-u)/0.28f)));
                    }
                }
                backdrop.px[y*out.w+x]=c;
            }
        }
        System.arraycopy(backdrop.px,0,out.px,0,out.px.length);
    }
    private static void fill(Lettering.Image m,int l,int t,int r,int b,int color,float a){
        for(int y=Math.max(0,t);y<Math.min(m.h,b);y++)for(int x=Math.max(0,l);x<Math.min(m.w,r);x++)
            m.px[y*m.w+x]=Lettering.mix(m.px[y*m.w+x],color,a);
    }
    /** The selected row's copper bar: a dark strip between the game's two lines (drawn ones before its pictures exist). */
    private void highlight(Lettering.Image m,Row r,float k){
        fill(m,r.left,r.top,r.right,r.bottom,0x0b0807,1);
        int t=Math.max(2,Math.round(8*k));
        for(int y=0;y<t;y++)for(int x=r.left;x<r.right;x++){
            if(x<0 || x>=m.w)continue;
            float u=(x-r.left)/(float)(r.right-r.left);
            int c,d;
            if(bar!=null){
                float v=y*2f/t; // (the strip's own top and bottom lines, two pixels each)
                c=sample(bar,u*(bar.w-1),v);d=sample(bar,u*(bar.w-1),bar.h-1-v);
            }else{
                float edge=1-Math.abs(2*y/(float)(t-1)-1);
                c=d=Lettering.mix(0x1a0c04,0xe08a3c,edge*(0.55f+0.45f*(float)Math.sin(u*9+1)));
            }
            if(r.top+y>=0 && r.top+y<m.h)m.px[(r.top+y)*m.w+x]=0xff000000|c;
            if(r.bottom-1-y>=0 && r.bottom-1-y<m.h)m.px[(r.bottom-1-y)*m.w+x]=0xff000000|d;
        }
    }
    /** Letters `em` units tall centered on x (their capitals from y down), smaller when they would not fit. */
    private int centered(Lettering.Image m,String s,float x,float y,float em,int[] color,float k){
        int size=size(s,em,m.w-80*k,k),w=text.width(s,size);
        text.draw(m,s,Math.round(x-w/2f),Math.round(y)-text.caps(size)[0],size,color);
        return w;
    }
    private int size(String s,float em,float most,float k){
        int size=Math.max(8,Math.round(em*1.2f*k));
        while(size>8 && text.width(s,size)>most)size--;
        return size;
    }
    /** Draws the screen, and sets where its rows are. insetRight, insetBottom: the camera hole's and rounded corners' room. */
    void draw(Lettering.Image m,Screen s,int insetRight,int insetBottom){
        float k=m.h/720f,mid=m.w/2f;
        background(m,s.setup);
        centered(m,"OPENTM2",mid,(s.setup?92:68)*k,s.setup?118:108,Lettering.ORANGE,k);
        float y=(s.setup?196:172)*k;
        if(!s.version.isEmpty() && s.title.isEmpty()){centered(m,s.version,mid,y,25,Lettering.PLAIN,k);y+=40*k;}
        if(!s.title.isEmpty()){y+=(s.setup?44:48)*k;centered(m,s.title,mid,y,40,Lettering.HEADING,k);y+=66*k;}
        if(s.percent>=0){
            int l=Math.round(mid-Math.min(500*k,m.w*0.42f)),r=m.w-l,t=Math.round(y+24*k),b=t+Math.round(52*k),e=Math.max(1,Math.round(2*k)),g=Math.round(6*k);
            fill(m,l,t,r,b,0xbcbcc4,1);fill(m,l+e,t+e,r-e,b-e,0,1);
            int to=l+e+g+(r-l-2*e-2*g)*s.percent/100;
            for(int i=t+e+g;i<b-e-g;i++)fill(m,l+e+g,i,to,i+1,Lettering.mix(0xffce46,0xec7612,(i-t)/(float)(b-t)),1);
            centered(m,s.percent+"%",mid,b+22*k,36,Lettering.ORANGE,k);
            y=b+84*k;
        }
        for(String line:s.lines){centered(m,line,mid,y,29,Lettering.PLAIN,k);y+=44*k;}
        // the rows: from below what is over them, or from their usual place
        float pitch=(s.rows.size()>4?74:88)*k,tall=78*k,top=Math.max(y+14*k,236*k);
        int n=0;
        for(Row r:s.all()){
            boolean quit=r.id==QUIT,on=s.selected==n++;
            int size=size(r.label,quit?40:46,m.w-120*k,k),w=text.width(r.label,size);
            int[] caps=text.caps(size);
            float cx=quit?m.w-insetRight-70*k-w/2f:mid,cy=quit?m.h-insetBottom-54*k:top+tall/2;
            r.left=Math.round(cx-w/2f-26*k);r.right=Math.round(cx+w/2f+26*k);
            float half=quit?33*k:Math.min(tall,pitch)/2;
            r.top=Math.round(cy-half);r.bottom=Math.round(cy+half);
            if(on)highlight(m,r,k);
            text.draw(m,r.label,Math.round(cx-w/2f),Math.round(cy-caps[1]/2f)-caps[0],size,Lettering.WHITE);
            if(!r.side.isEmpty()){
                int small=size(r.side,36,m.w-r.right-10*k,k);
                int[] c=text.caps(small);
                text.draw(m,r.side,r.right+Math.round(6*k),Math.round(cy-c[1]/2f)-c[0],small,Lettering.ORANGE);
            }
            if(!quit)top+=pitch;
        }
        List<Row> rows=s.all();
        Row on=rows.isEmpty()?null:rows.get(Math.max(0,Math.min(s.selected,rows.size()-1)));
        if(on!=null && s.notes.isEmpty() && !on.hint.isEmpty() && s.percent<0){
            // clear of Quit in the corner on narrow screens
            float room=m.w-2*(insetRight+260*k);
            int size=size(on.hint,27,Math.max(room,m.w*0.5f),k);
            text.draw(m,on.hint,Math.round(mid-text.width(on.hint,size)/2f),Math.round(Math.max(top+16*k,632*k))-text.caps(size)[0],size,Lettering.PLAIN);
        }
        float ny=608*k;
        for(String note:s.notes){centered(m,note,mid,ny,23,Lettering.GRAY,k);ny+=32*k;}
    }
}
