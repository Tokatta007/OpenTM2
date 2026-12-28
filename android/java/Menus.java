package com.badalibi.opentm2;

/** The words of the menu before the game, screen by screen. Plain Java (android/preview). */
final class Menus {
    static final int COUNT=6;
    static MenuArt.Screen main(String version,String update,String updateHint,boolean setupFailed){
        MenuArt.Screen s=new MenuArt.Screen();
        s.version="Android v"+version;
        s.rows.add(new MenuArt.Row(MenuArt.PLAY,"PLAY","Start the game."));
        MenuArt.Row u=new MenuArt.Row(MenuArt.UPDATE,"UPDATE GAME",updateHint);
        u.side=update;s.rows.add(u);
        s.rows.add(new MenuArt.Row(MenuArt.TOUCH,"TOUCH CONTROLS","Move, resize, or hide the buttons on the screen."));
        s.rows.add(new MenuArt.Row(MenuArt.REPORT,"REPORT A BUG","Saves the game's log to Downloads and opens Discord."));
        if(setupFailed)s.rows.add(new MenuArt.Row(MenuArt.DISC,"CHOOSE DISC FOLDER","The menus could not be made from the disc files. Choose them again."));
        return s;
    }
    static MenuArt.Screen first(String problem){
        MenuArt.Screen s=new MenuArt.Screen();
        s.setup=true;s.title="FIRST-TIME SETUP";
        if(problem.isEmpty()){
            s.lines.add("Choose the folder with your Twisted Metal 2 (USA) disc files:");
            s.lines.add("the .cue and all of its .bin files. You only do this once.");
        }else{
            s.lines.add(problem);
        }
        s.rows.add(new MenuArt.Row(MenuArt.DISC,"CHOOSE DISC FOLDER",""));
        s.notes.add("OpenTM2 is a fan project, not affiliated with or endorsed by");
        s.notes.add("Sony Interactive Entertainment.");
        return s;
    }
    static MenuArt.Screen progress(String title,String line,int percent,boolean setup){
        MenuArt.Screen s=new MenuArt.Screen();
        s.title=title;s.percent=percent;s.quit=false;s.setup=setup;
        s.lines.add(line);
        s.rows.add(new MenuArt.Row(MenuArt.CANCEL,"CANCEL",""));
        return s;
    }
    static MenuArt.Screen updating(String version,int percent){
        return progress("UPDATING TO "+version.toUpperCase(java.util.Locale.ROOT),"Android asks you to confirm when the download is done.",percent,false);
    }
    static MenuArt.Screen crashed(){
        MenuArt.Screen s=new MenuArt.Screen();
        s.title="THE GAME CLOSED UNEXPECTEDLY";
        s.lines.add("Report it on the OpenTM2 Discord so I can fix it.");
        s.rows.add(new MenuArt.Row(MenuArt.REPORT,"REPORT A BUG","Saves the game's log to Downloads and opens Discord."));
        s.rows.add(new MenuArt.Row(MenuArt.PLAY,"PLAY","Start the game."));
        return s;
    }
    static MenuArt.Screen example(int i){
        switch(i){
            case 0:return main("1.1.37","v1.1.38","Download and install the new version.",false);
            case 1:return first("");
            case 2:return updating("v1.1.38",62);
            case 3:return crashed();
            case 4:return progress("GETTING YOUR DISC READY","Copying track 3 of 12. You only do this once.",23,true);
            default:MenuArt.Screen s=main("1.1.37","","You have the newest version.",true);s.selected=5;return s;
        }
    }
}
