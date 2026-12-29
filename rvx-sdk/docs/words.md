# Words

The terms of the SDK pages. Names of the iPod's own firmware appear as Apple wrote them.

## The parts

| Word | Meaning |
|---|---|
| core | the part of RepriseOS that loads extensions, draws their screens and answers the `rv_` calls |
| extension | one `.rvx` file with code, texts and pictures |
| module | a part of an extension that loads on its own. Most extensions have one, `main` |
| entry | `rv_module_entry`, the function the core calls when it loads a module. `RV_EXTENSION` writes it. A menu entry is something else: a row in a menu |
| descriptor | the struct with a module's tables and callbacks. `RV_EXTENSION` fills it |
| handle | `rv_self`, your extension as an argument of a call |
| stock | Apple's own, as it is on an iPod without RepriseOS: a stock menu, a stock row |
| OSOS | Apple's firmware of the iPod classic. RepriseOS runs inside it |

## The screen

The display has 320 by 240 pixels.

| Word | Meaning |
|---|---|
| canvas | a screen whose picture and input are yours |
| pane | the right half of a menu such as Settings. It shows a caption and a picture for the highlighted row |
| push, pop | open a screen above the one on top, close it again |
| highlight | the selection bar on a row. Select, the button in the middle of the wheel, chooses that row |
| interface | an extension that draws the screens of all others in its own look |
| page | one screen as an interface sees it |
| host | the extension whose screen takes in a row of another extension |
| colour role | the use of a colour, such as text or background. A theme decides the colour |
| bitmap, BMap | a picture. `BMap` is Apple's name for one in memory |

## Running

| Word | Meaning |
|---|---|
| UI task | the thread that draws and handles input. Screen, row, timer and event callbacks run on it. While one runs, the iPod does not react: keep them short |
| `ready` | the callback at the end of the start, when the player, the library and the alarms exist |
| disk mode | a computer uses the iPod's disk. Open files close. Calls for the player and the library return `RV_NOT_READY` until it ends |
| Hold | the lock switch at the top of the iPod |
| preload | load a module or picture together with `main` |

## Changing Apple's code

| Word | Meaning |
|---|---|
| hook | your function in place of, or around, a call inside Apple's code |
| hook site, `RV_SITE_` | a place in Apple's code with a name that takes hooks |
| filter, replace | a hook that hands on to the next one, a hook that is alone at its site |
| raw site | a place without a name, given by its address |
| symbol | the name of a function or value in Apple's firmware, in `osos-2.0.5.h` |
