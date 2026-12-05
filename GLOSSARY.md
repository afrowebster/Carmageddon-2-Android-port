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

## Widescreen

**Widescreen view**:
The picture shown **In race**: the race's 3D scene is widened to the screen's aspect ratio while the **HUD** keeps its 4:3 shape and position, apart from the pieces moved to make room for the touch controls. Outside a race, everything is shown 4:3 in the middle of the screen.
_Avoid_: Hor+, race wide

**HUD**:
The game's 2D race overlay drawn over the 3D scene: timer, condition bars, power-ups, **Head-up map**.

**Head-up map**:
The small map of the surroundings the game draws in the bottom-right corner of the **HUD**; the **Widescreen view** moves it to the top-left at twice its size.
_Avoid_: minimap

**Held power-up**:
The **HUD** panel showing the power-up the player is holding, which widens while the player cycles through power-ups.

**Backdrop**:
The sky tiles the game draws before the 3D scene of each frame.
_Avoid_: sky band

## Screen and controls

**Race screen**:
Everything on the screen **In race**, placed in one frame of reference: the **Widescreen view** with its **HUD**, the **Touch controls** around it, and the **Performance readout**.
_Avoid_: layout, race view

**Touch controls**:
The on-screen buttons that play the game by touch **In race** (steering, accelerate, brake, handbrake, power-ups, repair, recover, BUY, pause), plus the whole screen acting as a mouse in the menus. Hidden while a game controller is in use.
_Avoid_: touch overlay, virtual gamepad

**Game control**:
One of the game's own controls (steer, accelerate, use power-up, repair, pause, menu up/down/OK...), each on its key in the game's default key set. **Touch controls** and the game controller both press Game controls.
_Avoid_: action, binding, key (a key is what a Game control is delivered as)

**BUY fan**:
The three **Touch controls** (Armour, Power, Offensive) that fan out around the BUY coin while it is open.

**Chord**:
Two **Touch controls** pressed by one finger where their touch zones meet: accelerate with use power-up, or accelerate with handbrake.

**Performance readout**:
The one-line frame-rate and timing display in the top-left corner; tapping it changes the **Frame cap**.
_Avoid_: perf overlay, FPS counter

**Frame cap**:
The most frames per second the game is shown at: 30, 60, 120 or unlimited. Remembered between runs; changed by tapping the **Performance readout** or pressing F9.
_Avoid_: fps limit, frame limiter
