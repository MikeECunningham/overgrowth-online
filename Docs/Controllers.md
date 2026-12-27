# Controllers

[Back to the documentation](README.md)

Xbox and PlayStation controllers work in the game and in all menus. The game shows the icons of the controller you use, and changes to keys when you go back to the keyboard. The settings are in **Settings > Gamepad**.

For split-screen play, see [adding another player in camp](Playing-Online.md#bring-another-player-on-this-computer).

## Buttons

| Action | Classic (default) | Modern |
|---|---|---|
| Move, look | Left stick, right stick | the same |
| Attack | RT / R2 | the same |
| Grab, block | LT / L2 | the same |
| Jump | RB / R1 | A / Cross |
| Crouch, roll | LB / L1 | B / Circle |
| Draw or sheathe a weapon | A / Cross | X / Square |
| Throw or pick up | X / Square | Y / Triangle |
| Skip dialogue | B / Circle | the same |
| Next camera view | Right stick pressed | the same |
| Scoreboard | Back / Create | the same |
| Menu | Start / Options | the same |

Actions can be changed one by one on the Buttons page.

In menus, use the D-pad to move, A / Cross to choose and B / Circle to go back.

## What you feel

| | Xbox | DualShock 4 | DualSense |
|---|---|---|---|
| Vibration | Yes | Yes | Yes |
| Triggers | Vibrate, on models that have motors in them | No | Adaptive resistance |
| Light bar shows your health | No | Yes | Yes |

- **Vibration** tells a blow taken, a blow landed and a blow stopped apart. You also feel hard landings, grabbing a ledge and changing weapons.
- **The right trigger** of a DualSense has a point to pull through, heavier with a big sword, a spear or a staff than with a knife. It goes stiff for a moment when your blow is stopped.
- **The left trigger** resists while you hold on to someone or something.

Vibration strength (0 to 150%), the triggers and the light bar each have a setting, and a button there lets you try them.

## If something doesn't work

- **Xbox icons on a PlayStation controller, or no trigger effects:** Steam Input is probably presenting it as an Xbox controller. Turn Steam Input off in Overgrowth's controller settings in Steam and restart the game. You can also choose the icons yourself under "Buttons shown".
- **No vibration at all:** unplug the controller and connect it again.

An Xbox controller and a DualSense were tested. The DualShock 4 is supported in the code but hasn't been tried. The DualSense we used had a broken left trigger, so its effects are untested as well.

## For mod authors

These functions are available in every script. The stock game doesn't have them, so a script that calls them won't compile there.

| Function | |
|---|---|
| `int ControllerKind(int player)` | Whose icons are shown: 0 none, 1 Xbox, 2 PlayStation |
| `string ControllerIcon(int input)` | A button's icon as text, to put into any string. Empty if it has none. `input` is one of the script's controller inputs, such as `ControllerInput::A` |
| `void ControllerVibrate(int player, float low, float high, float seconds)` | The two motors, 0 to 1 |
| `void ControllerVibrateTriggers(int player, float left, float right, float seconds)` | The motors in the triggers (Xbox) |
| `void ControllerTrigger(int player, int side, int mode, float start, float end, float force, float hertz)` | A DualSense trigger. `side`: 0 left, 1 right. `mode`: 0 free, 1 stiff from `start` on, 2 a point to pull through between `start` and `end`, 3 shaking |
| `void ControllerLight(int player, float r, float g, float b)` | The light bar |

A trigger goes free by itself after about 0.3 seconds, so ask for the effect again every update while it should last. The player's settings always apply. `Data/Scripts/gameplay/pad_feel.as` is a complete example.
