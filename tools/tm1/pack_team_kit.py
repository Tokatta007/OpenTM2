"""Pack the team color kit (team_kit.py and what it needs, three .bat files, and the instructions) into one zip:
  python tools/tm1/pack_team_kit.py OUT.zip
Nothing from a disc goes in it."""
import os
import sys
import zipfile

HERE = os.path.dirname(os.path.abspath(__file__))
FILES = ['tm1/' + n for n in ('team_kit.py', 'team_paint.py', 'characters.py', 'car_model.py', 'media.py', 'mips.py',
                              'tm1_disc.py', 'tm1_exe.py')] + ['disc/tim.py']
README = """TM1 team colors kit

Pick which parts of each Twisted Metal 1 car take the team's color in team games. You paint the parts in magenta, and
the preview shows the car in all four team colors.

You need:
- Python 3 (free in the Microsoft Store, or from python.org)
- Your own Twisted Metal 1 and Twisted Metal 2 discs (USA) as .cue, .bin, or .zip files

1. Unzip the kit, and double-click "1 - Make the pictures". It asks for your two discs the first time. Each car gets
   a folder in "cars":
     texture.png   the car's texture, to look at
     mask.png      the one you paint
     colors.txt    three numbers
2. Open texture.png and mask.png in your paint program (texture.png as a layer underneath helps). Paint mask.png with
   pure magenta (255, 0, 255) where the team's color goes. Any other color means that part keeps its own color.
   Use a hard brush (the pencil), keep the picture's size, and save it as a PNG.
3. Want it stronger or brighter? Change the numbers in colors.txt:
     strength      0 to 100: how strong the team's color is
     brightness    10 to 400: 100 leaves it as it is (a dark car needs more)
     lift          0 to 80: added light, for parts that are almost black
4. Double-click "2 - Preview". Each car you changed gets a new preview.png: the original, red, blue, green, and yellow,
   front and back. Repeat until you like it.
5. Double-click "3 - Pack to send back", and send me team-colors.zip.

- Each mask starts with the colors I have now, so you only need to change what you don't like.
- A car with its own small pictures for some parts (tires, guns) keeps them: only texture.png can take the color.
- Please don't share the texture.png, preview.png, or model files: they come from your disc. team-colors.zip has only
  your masks and numbers.
- To start a car over, delete its mask.png and run step 1 again.
"""
BAT = """@echo off\r
title TM1 team colors kit\r
cd /d "%~dp0"\r
set TEAM_KIT=%CD%\r
set PY=python\r
py -3 --version >nul 2>nul && set PY=py -3\r
%PY% --version >nul 2>nul || (echo Python is not installed: get Python 3 from the Microsoft Store, then try again. & pause & exit /b)\r
%PY% "tools\\tm1\\team_kit.py" COMMAND\r
echo.\r
pause\r
"""


def main():
    out = sys.argv[1]
    with zipfile.ZipFile(out, 'w', zipfile.ZIP_DEFLATED) as z:
        top = 'TM1 Team Colors Kit/'
        z.writestr(top + 'READ ME FIRST.txt', README.replace('\n', '\r\n'))
        for name, command in (('1 - Make the pictures', 'make'), ('2 - Preview', 'preview'), ('3 - Pack to send back', 'send')):
            z.writestr(top + name + '.bat', BAT.replace('COMMAND', command))
        for f in FILES:
            z.write(os.path.join(HERE, '..', f), top + 'tools/' + f)
    print(out)


if __name__ == '__main__':
    main()
