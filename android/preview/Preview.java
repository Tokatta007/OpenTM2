package com.badalibi.opentm2;

import java.awt.image.BufferedImage;
import java.io.*;
import javax.imageio.ImageIO;

/** The menu before the game drawn on a PC: java -cp <classes> com.badalibi.opentm2.Preview <flexure.atlas> <ui folder> <out folder> [WxH] */
final class Preview {
    public static void main(String[] a)throws Exception{
        MenuArt art=new MenuArt(new Lettering(new FileInputStream(a[0])));
        art.pictures(new File(a[1]));
        String[] size=(a.length>3?a[3]:"1600x720").split("x");
        int w=Integer.parseInt(size[0]),h=Integer.parseInt(size[1]);
        for(int i=0;i<Menus.COUNT;i++){
            Lettering.Image m=new Lettering.Image(w,h);
            long t=System.nanoTime();
            art.draw(m,Menus.example(i),0,0);
            BufferedImage out=new BufferedImage(w,h,BufferedImage.TYPE_INT_RGB);
            out.setRGB(0,0,w,h,m.px,0,w);
            ImageIO.write(out,"png",new File(a[2],"menu-"+w+"-"+i+".png"));
            System.out.println("menu "+i+": "+(System.nanoTime()-t)/1000000+" ms with the file");
        }
    }
}
