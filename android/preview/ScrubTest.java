package com.badalibi.opentm2;

/** java -cp <classes> com.badalibi.opentm2.ScrubTest: what Report a Bug takes out, and what it leaves. */
final class ScrubTest {
    public static void main(String[] a){
        String[][] t={
            {"joined 40.160.239.165:47010 ok","joined [address]:47010 ok"},
            {"OpenTM2 v1.1.37 at 12:34:56 gv 1:2:3","OpenTM2 v1.1.37 at 12:34:56 gv 1:2:3"},
            {"from 2607:5300:203:abcd::1 now","from [address] now"},{"[fe80::1ff:fe23:4567:890a]:47010","[[address]]:47010"},
            {"2001:db8:0:0:0:0:2:1","[address]"},{"mail me@some.where.com","mail [email]"},
            {"secret = 0123abcd","secret = [removed]"},{"std::vector 0.5 1.25.3","std::vector 0.5 1.25.3"},
            {"unlocked secret level 3","unlocked secret level 3"},{"192.168.1.20","[address]"}};
        int bad=0;
        for(String[] x:t){String r=Scrub.clean(x[0]);if(!r.equals(x[1])){bad++;System.out.println("BAD "+x[0]+" -> "+r);}}
        System.out.println(bad==0?"scrub: all "+t.length+" right":"scrub: "+bad+" wrong");
        System.exit(bad==0?0:1);
    }
}
