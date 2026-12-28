package com.badalibi.opentm2;

import java.util.regex.*;

/** Takes private details out of a report before it is saved. Plain Java (android/preview tests it). */
final class Scrub {
    private static final Pattern V4=Pattern.compile("(?<![0-9.])(?:\\d{1,3}\\.){3}\\d{1,3}(?![0-9.]*[0-9])");
    private static final Pattern V6=Pattern.compile("(?i)(?<![\\w:.])(?:[0-9a-f]{1,4}:){7}[0-9a-f]{1,4}(?![\\w:])|(?<![\\w:.])(?:[0-9a-f]{1,4}(?::[0-9a-f]{1,4}){0,6})?::(?:[0-9a-f]{1,4}(?::[0-9a-f]{1,4}){0,6})?(?![\\w:])");
    private static final Pattern MAIL=Pattern.compile("[A-Za-z0-9._%+-]+@[A-Za-z0-9.-]+\\.[A-Za-z]{2,}");
    private static final Pattern KEYS=Pattern.compile("(?im)^(\\s*(?:secret|token|password|id_secret)\\s*[=:]\\s*)\\S.*$");
    static String clean(String s){
        s=V4.matcher(s).replaceAll("[address]");
        Matcher m=V6.matcher(s);
        StringBuffer out=new StringBuffer();
        while(m.find())m.appendReplacement(out,m.group().length()<=2?"::":"[address]"); // (a bare "::" stays)
        m.appendTail(out);
        s=MAIL.matcher(out).replaceAll("[email]");
        return KEYS.matcher(s).replaceAll("$1[removed]");
    }
}
