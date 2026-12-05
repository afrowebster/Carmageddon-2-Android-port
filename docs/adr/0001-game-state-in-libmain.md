# Game state lives in libmain, not libgame

The **Hooks**, the **In race** state and the game-memory edits (camera aspect, sky cache) live in the runtime (libmain, `c2/gamestate.c`), even though libmain is otherwise meant to hold no game code and the hook list (`tools/hooks.txt`) is baked into libgame. libgame is freestanding and sees the runtime only through the RtApi table. Hosting the game state there would mean routing the clock through RtApi and adding a second table so that the renderer and touch overlay could ask libgame whether the game is **In race**. The template APK is Carmageddon II-specific anyway.

## Consequences

The runtime and libgame must come from the same release. The builder re-lifts when `hooks.txt` changes, and a test checks that every address in `hooks.txt` is handled by `c2/gamestate.c`. RtApi carries no hook-set version.
