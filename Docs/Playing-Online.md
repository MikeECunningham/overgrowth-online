# Playing online

[Back to the documentation](README.md)

**Main menu > Multiplayer** has three choices: host a camp, join a game (public games, Steam friends or direct IP), and your character.

Everyone needs the same version of Overgrowth Online and the same active mods. Steam features need the Steam client. The [standalone Linux build](../COMPILING.md#linux) can host or join by direct IP.

## The camp

A camp is a small level where everyone gathers as their own character. The host picks the next game on a card and starts it when the players are ready. Afterwards everyone returns to the camp, with the results on its board.

| Game | What it is |
|---|---|
| **Story co-op** | The campaigns' levels together, at a difficulty the host picks. Teammates can revive those who go down. |
| **Arena** | Free for all, two to four sides, or a duel ladder where the winner stays. Bots fill the empty places. |
| **Landscape** | A walk through a [generated land](Generated-Maps.md). |
| **Build a level** | Several people in one editor, live. See [Building levels together](Building-Levels.md). |

### Bring another player on this computer

1. In camp, open **People**, choose **Add pad**, then press a button on the controller you want to add. Plugging it in alone leaves the roster unchanged.
2. Repeat for up to four players on this computer. The host and guests can each do this, subject to the camp's player limit. Choose **Remove pad** to take off the last player added.
3. The leader on each computer chooses **Ready party** for everyone there. Each player has a separate character and score. In a team arena the leader can change an extra player's side in **People** if the host allows it.

Camp, cutscenes and the editor use one shared view. In play two players get a top and bottom view, and three or four use a grid. For an unplugged controller, reconnect it and press a button to resume the same seat.

### Pick a map and rules

On the expedition card, **Builds** shows the original map and [saved builds of it](Building-Levels.md#map-builds). **Edit in Build** puts the selected map on the card for editing. Start when everyone is ready. Generated maps have no fixed original to select here.

**Presets** has two lists. **Expeditions** remembers both the map and the rules. **Rule sets** saves just the settings for Story, Arena or Build. Choose a map first, then load a rule set for that mode. The selected build stays on the card. The host keeps both kinds of presets locally.

## The arena

- **Match:** first to a number of points, a number of rounds, or minutes.
- **Teams wear their colour:** dyed clothes and a soft light on the edges tell friend from foe without the HUD. The host can turn it down or off.
- **Bots** fight at any difficulty up to [Insane](Insane-AI.md).
- **Weapons:** one kind for everybody, random, random but all alike, one in the middle, those on the map, or none. Shields and a randomizer are optional.
- **A fair start:** opponents start out of throwing range where the arena has the room, and nothing can be thrown in the first 2 seconds. On generated arenas the places are drawn anew every round.

## Hosting

- **Who may join:** public, friends or invite only, with an optional password, "Ask to join", and spectators.
- **The host can** kick, ban, or hand the camp over to another player with "Make host". Anyone can mute a player for themselves.
- **Story characters:** everyone plays as their own character, or as the hero the level was made for.
- **Cheats and the weather** are the host's. The host decides who else may cheat.
- **Direct IP** needs UDP port 25744 open on the host, and shows the host's IP address to those who join.

How it works underneath is in [Networking](Networking.md).
