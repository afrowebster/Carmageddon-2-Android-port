# Carmageddon II port

A static recompilation of Carmageddon II, running on Android and desktop with widescreen and touch controls added.

## Game state

**Race loop**:
The game's per-frame loop while a race is being played, which among other things updates the race timer.
_Avoid_: game loop, race frame

**In race**:
The state in which the **Race loop** is running and updating the race timer. This covers the countdown and driving. It excludes the pause menu, the post-race wrecks gallery, front-end menus, videos and loading screens.
_Avoid_: racing, in 3D, race view

**Wrecks gallery**:
The post-race screen showing the wrecked opponents; it draws 3D cars but is not **In race**.
_Avoid_: post-race gallery

**Hook**:
A point in the game's own code where the port takes control to observe or change game state.
_Avoid_: patch (a **Patch** changes the game's code bytes at build time; a **Hook** runs port code at run time)

**Patch**:
A change to the game's code bytes, made once when the game is recompiled.
