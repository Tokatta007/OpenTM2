package com.badalibi.opentm2;

import java.io.*;
import java.nio.*;

/** The game's menu lettering (fonts/flexure.atlas), drawn as src/ui/text.c draws it. Plain Java, no Android classes, so
 *  tools can draw the same menu on a PC (android/preview). */
final class Lettering {
    /** An RGB picture, 0xffRRGGBB, row by row. */
    static final class Image {
        final int w,h;
        final int[] px;
        Image(int w,int h){this.w=w;this.h=h;px=new int[w*h];java.util.Arrays.fill(px,0xff000000);}
    }
    // {top, bottom} of a letter's fill
    static final int[] WHITE={0xffffff,0xc4c4cc}, ORANGE={0xffce46,0xec7612}, PLAIN={0xe6e6e6,0xbababe},
        HEADING={0xececf2,0x9696a2}, GRAY={0x9a9aa4,0x78787c};
    private static final float BOLD=0.01f,WIDE=1.083f,TRACK=0.064f;

    private final int ascent,descent,aw;
    private final float scale,dist;
    private final int[][] glyphs; // cp, adv, lsb, x0, y0, x1, y1, sx, sy, sw, sh, xoff, yoff
    private final short[][] kern=new short[96][96];
    private final byte[] atlas;

    Lettering(InputStream in)throws IOException{
        ByteArrayOutputStream all=new ByteArrayOutputStream();
        byte[] buf=new byte[65536];int n;
        while((n=in.read(buf))!=-1)all.write(buf,0,n);
        ByteBuffer b=ByteBuffer.wrap(all.toByteArray()).order(ByteOrder.LITTLE_ENDIAN);
        byte[] magic=new byte[8];b.get(magic);
        if(!new String(magic,"US-ASCII").equals("TM2GLYF1"))throw new IOException("Not a lettering atlas");
        int[] head=new int[8];for(int i=0;i<8;i++)head[i]=b.getInt();
        ascent=head[1];descent=head[2];aw=head[5];
        scale=b.getFloat();dist=b.getFloat();
        glyphs=new int[head[0]][13];
        for(int[] g:glyphs)for(int i=0;i<13;i++)g[i]=b.getInt();
        for(int i=0;i<head[4];i++){
            int l=b.getInt(),r=b.getInt(),v=b.getInt();
            if(l>=32 && l<128 && r>=32 && r<128)kern[l-32][r-32]=(short)v;
        }
        atlas=new byte[aw*head[6]];b.get(atlas);
    }
    private int[] find(int cp){for(int[] g:glyphs)if(g[0]==cp)return g;return null;}
    private int[] glyph(int cp){int[] g=find(cp);return g!=null?g:find('?');}
    private float units(int size){return size/(float)(ascent-descent);}
    private int kerned(String s,int i){
        int a=s.charAt(i),b=s.charAt(i+1);
        return a>=32 && a<128 && b>=32 && b<128?kern[a-32][b-32]:0;
    }
    int width(String s,int size){
        float x=0,sx=units(size)*WIDE;
        int e=(int)(size*BOLD+0.5f);
        for(int i=0;i<s.length();i++){
            boolean more=i+1<s.length();
            x+=glyph(s.charAt(i))[1]*sx+e+(more?size*TRACK:0);
            if(more)x+=kerned(s,i)*sx;
            x=(int)(x+0.5f);
        }
        return (int)(x+0.5f);
    }
    /** The capitals' top below y, and their height. */
    int[] caps(int size){
        int[] H=find('H');float s=units(size);
        int tall=(int)(H[6]*s+0.5f);
        return new int[]{(int)(ascent*s+0.5f)-tall,tall};
    }
    private float sample(int[] g,float u,float v){
        int iu=(int)(u<0?u-1:u),iv=(int)(v<0?v-1:v);
        float fu=u-iu,fv=v-iv,s=0;
        for(int k=0;k<4;k++){
            int x=iu+(k&1),y=iv+(k>>1);
            float w=((k&1)!=0?fu:1-fu)*((k>>1)!=0?fv:1-fv);
            if(x>=0 && y>=0 && x<g[9] && y<g[10])s+=w*(atlas[(g[8]+y)*aw+g[7]+x]&255);
        }
        return s;
    }
    private void stamp(int[] cov,int w,int h,int[] g,float sx,float sy,float shift,int penX,int penY,int e){
        if(g==null || g[9]<=0 || g[10]<=0)return;
        float kx=sx/scale,ky=sy/scale,k=Math.min(kx,ky);
        int x0=(int)(g[11]*kx+shift+(g[11]<0?-1:0)),y0=(int)(g[12]*ky+(g[12]<0?-1:0));
        int gw=(int)(g[9]*kx)+3,gh=(int)(g[10]*ky)+3;
        for(int j=0;j<gh;j++)for(int i=0;i<gw;i++){
            float u=(x0+i+0.5f-shift)/kx-g[11]-0.5f,v=(y0+j+0.5f)/ky-g[12]-0.5f;
            float d=(sample(g,u,v)-128f)/dist*k+0.5f;
            int c=d<=0?0:d>=1?255:(int)(d*255+0.5f);
            if(c==0)continue;
            for(int dy=0;dy<=e/2;dy++)for(int dx=0;dx<=e;dx++){
                int X=penX+x0+i+dx,Y=penY+y0+j+dy;
                if(X>=0 && X<w && Y>=0 && Y<h && c>cov[Y*w+X])cov[Y*w+X]=c;
            }
        }
    }
    private static int[] grow(int[] in,int w,int h,int r){
        int[] tmp=new int[w*h],out=new int[w*h];
        for(int y=0;y<h;y++)for(int x=0;x<w;x++){
            int m=0;
            for(int d=Math.max(-r,-x);d<=r && x+d<w;d++)m=Math.max(m,in[y*w+x+d]);
            tmp[y*w+x]=m;
        }
        for(int y=0;y<h;y++)for(int x=0;x<w;x++){
            int m=0;
            for(int d=Math.max(-r,-y);d<=r && y+d<h;d++)m=Math.max(m,tmp[(y+d)*w+x]);
            out[y*w+x]=m;
        }
        return out;
    }
    static int blend(int p,int c,int a){
        int r=((p>>16&255)*(255-a)+(c>>16&255)*a)/255,g=((p>>8&255)*(255-a)+(c>>8&255)*a)/255,b=((p&255)*(255-a)+(c&255)*a)/255;
        return 0xff000000|r<<16|g<<8|b;
    }
    static int mix(int a,int b,float t){return blend(a,b,Math.max(0,Math.min(255,Math.round(t*255))));}
    void draw(Image dst,String s,int x,int y,int size,int[] fill){
        if(s.isEmpty())return;
        float sc=units(size);
        int e=(int)(size*BOLD+0.5f),r=Math.max(1,size>90?size/20:size/14),sh=size>90?r*2/3:r+1,pad=r+sh+1;
        int w=width(s,size)+2*pad+2,h=size+2*pad+e,base=pad+(int)(ascent*sc+0.5f);
        int[] cov=new int[w*h];
        float cap=find('H')[6]*sc,fit=(int)(cap+0.5f)/cap,pen=pad,sx=sc*WIDE,sy=sc*fit;
        for(int i=0;i<s.length();i++){
            char c=s.charAt(i);
            pen=(int)(pen+0.5f);
            int[] g=glyph(c);
            int p=(int)pen;
            if(c==':'){ // two small square dots, as the game's
                int ox=(int)(45*sx+0.5f);
                stamp(cov,w,h,glyph('.'),sx*0.7f,sy*0.7f,0,p+ox,base,e);
                stamp(cov,w,h,glyph('.'),sx*0.7f,sy*0.7f,0,p+ox,base-(int)(348*sy+0.5f),e);
            }else{
                stamp(cov,w,h,g,sx,sy,0,p,base,e);
                if(c=='i' || c=='j')stamp(cov,w,h,find(0x2d9),sx,sy,0,p+(int)((c=='i'?27:16)*sx+0.5f),base,e);
            }
            pen+=g[1]*sx+e+size*TRACK;
            if(i+1<s.length())pen+=kerned(s,i)*sx;
        }
        for(int i=0;i<cov.length;i++){
            float v=(cov[i]/255f-0.5f)*2.2f+0.5f;
            cov[i]=v<0?0:v>1?255:(int)(v*255+0.5f);
        }
        int[] line=grow(cov,w,h,r);
        int top=base-(int)(ascent*sc*0.72f),ox=x-pad,oy=y-pad;
        for(int j=0;j<h+sh;j++){
            int Y=oy+j;if(Y<0 || Y>=dst.h)continue;
            int color=mix(fill[0],fill[1],Math.max(0,Math.min(1,(j-top)/(float)(base-top))));
            for(int i=0;i<w+sh;i++){
                int X=ox+i;if(X<0 || X>=dst.w)continue;
                int at=Y*dst.w+X,si=i-sh,sj=j-sh,q=dst.px[at];
                if(si>=0 && sj>=0 && line[sj*w+si]!=0)q=blend(q,0,line[sj*w+si]*150/255);
                if(i<w && j<h){
                    if(line[j*w+i]!=0)q=blend(q,0,line[j*w+i]);
                    if(cov[j*w+i]!=0)q=blend(q,color,cov[j*w+i]);
                }
                dst.px[at]=q;
            }
        }
    }
}
