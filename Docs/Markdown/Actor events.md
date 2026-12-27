# Calling another character from AngelScript

Overgrowth Online exposes two synchronous calls on `MovementObject`.
Use a **typed event** when older controllers need to receive a text version.
Use a **named action** when the other character already implements a function.

## Typed events

For example, a scout could call this once per listening character.

```angelscript
void TellAlly(MovementObject@ ally, const vec3 &in location, int threat_id) {
    string message = "scout_warning " + threat_id;
    ally.ReceiveActorEvent("scout_warning", location, 1.0f, this_mo.GetID(),
                           threat_id, message);
}
```

The receiving body and mind share a script module. The body opts in with the
empty declaration `void AcceptActorEvents() {}`. The standard `aschar.as`
already declares it. A custom mind can implement the following handler.

```angelscript
bool OnActorEvent(const string &in topic, const vec3 &in position,
                  float amount, int source, int kind) {
    if(topic != "scout_warning") return false;
    Log(info, "Scout " + source + " spotted " + kind);
    return true;
}
```

If you use the standard mind, extend its existing handler. Returning
`true` consumes the event. Returning `false`, omitting the body marker or
omitting the handler sends the last argument through the usual
`ReceiveMessage` path once. Return `false` before applying changes if the
text handler should do the work. A callback that fails or suspends is
never retried as text.

* The caller supplies the text fallback. Include every detail that an older
  receiver needs. The two scripts agree on the meaning of the payload.
* The receiver can use the supplied references during the call. Copy any
  values that must live longer.
* The same depth guard applies to text and typed messages. Beyond 32 nested
  deliveries the game queues the text version. To delay a message explicitly,
  keep using `QueueScriptMessage`.
* The game still suppresses duplicate hotspot effects on network proxies and
  during revive grace. Neither API sends a network packet or grants authority
  over another player.

The stock `nearby_sound` event passes position, range, emitter ID and sound
type. The broad query uses the original range. The emitter performs the old
decimal conversion once so typed and text listeners agree at the edge of
hearing. The receiving AI still handles species and hearing
modifiers.

## Named actions

```angelscript
if(!ally.TryActorAction("AddFollower", this_mo.GetID())) {
    // This controller has no matching overload. Use its older API if needed.
}
```

Supply a plain ASCII identifier of up to 96 characters and zero, one or two
`int` arguments. The target must provide a global `void` function with that
exact signature. The game resolves it in the current controller module and
clears cached lookups when the module changes. A string containing a call
expression, a namespace or several statements is rejected.

`false` means there was no usable action. `true` means the request was
handled, including a suppressed network effect or a call that raised an
exception. Avoid retrying a handled request. A chain of named actions is
limited to 32 active script contexts. `SetTethered` needs the game's ownership
transfer and must continue through its existing path. `Execute` remains
available for script code that cannot be expressed as one named action.

## Checking a build

Build the SDK regression test from a configured Overgrowth Online checkout.

```sh
cmake --build Build --config Release --target check_script_bindings
```

With Overgrowth game data installed, set `OGMP_EXE` to the absolute path of
the game executable. Set `OVERGROWTH_DATA` to the installed game folder if
needed. On Linux run the following command from the Overgrowth Online repository.

```sh
unshare -Urn sh -c 'ip link set lo up && python3 -B Tools/test_actor_events.py'
```

This creates temporary mod profiles and exercises both controller halves,
nested events, a declined callback, overloads, hearing thresholds, recycled
IDs and live controller swaps. It also broadcasts a sound through the stock
`AISound` function. The test compares the delivery order with the sphere
query and checks each recipient's payload, including when a player and an
AI in the same scene use different handlers.
