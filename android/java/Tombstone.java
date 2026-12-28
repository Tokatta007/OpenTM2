package com.badalibi.opentm2;

import java.nio.charset.StandardCharsets;
import java.util.*;

/** Android's record of a native crash (a tombstone, protobuf): what happened and the crashed thread's calls. The memory
 *  dumps and system logs in it are left out. Plain Java. */
final class Tombstone {
    private final byte[] b;private int p;private final int end;
    private int field,wire;private long number;private int from,to;
    private Tombstone(byte[] b,int from,int to){this.b=b;p=from;end=to;}
    private long varint(){
        long v=0;
        for(int s=0;s<64;s+=7){int c=b[p++];v|=(long)(c&127)<<s;if(c>=0)return v;}
        throw new IllegalStateException();
    }
    private boolean next(){
        if(p>=end)return false;
        long tag=varint();field=(int)(tag>>>3);wire=(int)(tag&7);number=0;
        if(wire==0)number=varint();
        else if(wire==1)p+=8;
        else if(wire==5)p+=4;
        else if(wire==2){int n=(int)varint();if(n<0 || n>end-p)throw new IllegalStateException();from=p;to=p+=n;}
        else throw new IllegalStateException();
        return true;
    }
    private Tombstone inside(){return new Tombstone(b,from,to);}
    private String text(){return new String(b,from,to-from,StandardCharsets.UTF_8);}
    static String text(byte[] data){
        StringBuilder s=new StringBuilder();
        try{
            Tombstone t=new Tombstone(data,0,data.length);
            long tid=-1;
            Map<Long,Tombstone> threads=new HashMap<>();
            while(t.next()){
                if(t.field==6)tid=t.number;
                else if(t.field==10){
                    Tombstone g=t.inside();s.append("signal");
                    while(g.next()){
                        if(g.field==2 || g.field==4)s.append(' ').append(g.text());
                        else if(g.field==9)s.append(" at 0x").append(Long.toHexString(g.number));
                    }
                    s.append('\n');
                }else if(t.field==14)s.append("abort: ").append(t.text()).append('\n');
                else if(t.field==16){
                    Tombstone e=t.inside(),v=null;long key=0;
                    while(e.next()){if(e.field==1)key=e.number;else if(e.field==2)v=e.inside();}
                    if(v!=null)threads.put(key,v);
                }
            }
            Tombstone thread=threads.get(tid);
            int n=0;
            while(thread!=null && thread.next()){
                if(thread.field==2)s.append("thread ").append(thread.text()).append('\n');
                else if(thread.field==4 && n<64){
                    Tombstone f=thread.inside();long pc=0,off=0;String name="",file="";
                    while(f.next()){
                        if(f.field==1)pc=f.number;else if(f.field==5)off=f.number;
                        else if(f.field==4)name=f.text();else if(f.field==6)file=f.text();
                    }
                    s.append(String.format(Locale.ROOT,"  #%02d pc %016x  %s",n++,pc,file.substring(file.lastIndexOf('/')+1)));
                    if(!name.isEmpty())s.append(" (").append(name).append('+').append(off).append(')');
                    s.append('\n');
                }
            }
        }catch(RuntimeException e){s.append("(the rest of Android's record could not be read)\n");}
        return s.toString();
    }
}
