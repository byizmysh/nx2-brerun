#pragma once

// Emit a single canonical D-pad direction so the two sticks and digital pad
// share the same initial step, repeat cadence and release behaviour.
typedef struct { u64 direction, next; bool blocked; } NavigationRepeat;
enum { GRID_STICK_ENGAGE = 13200, GRID_STICK_RELEASE = 10000,
       GRID_REPEAT_DELAY_NS = 210000000, GRID_REPEAT_INTERVAL_NS = 85000000 };

static u64 stick_direction(HidAnalogStickState stick, u64 previous) {
    const int ax = abs(stick.x), ay = abs(stick.y);
    const u64 horizontal = stick.x < 0 ? HidNpadButton_Left : HidNpadButton_Right;
    const u64 vertical = stick.y < 0 ? HidNpadButton_Down : HidNpadButton_Up;
    // Avoid a flicker between directions on diagonals and at the dead-zone edge.
    if (previous == horizontal && ax >= GRID_STICK_RELEASE && ax + 3000 >= ay) return horizontal;
    if (previous == vertical && ay >= GRID_STICK_RELEASE && ay + 3000 >= ax) return vertical;
    if (ax < GRID_STICK_ENGAGE && ay < GRID_STICK_ENGAGE) return 0;
    return ax > ay ? horizontal : vertical;
}

static u64 digital_direction(u64 bits, u64 previous) {
    if (previous & bits) return previous;
    if (bits & HidNpadButton_Up) return HidNpadButton_Up;
    if (bits & HidNpadButton_Down) return HidNpadButton_Down;
    if (bits & HidNpadButton_Left) return HidNpadButton_Left;
    return bits & HidNpadButton_Right;
}

static u64 navigation_buttons(NavigationRepeat *repeat, bool ready, u64 repeat_axes, u64 held, u64 pressed,
                              HidAnalogStickState left, HidAnalogStickState right, uint64_t now) {
    const u64 dpad = HidNpadButton_Left | HidNpadButton_Right | HidNpadButton_Up | HidNpadButton_Down;
    const u64 arrows = HidNpadButton_AnyLeft | HidNpadButton_AnyRight | HidNpadButton_AnyUp | HidNpadButton_AnyDown;
    u64 direction = digital_direction(held & dpad, repeat->direction);
    if (!direction) direction = stick_direction(left,repeat->direction);
    if (!direction) direction = stick_direction(right,repeat->direction);
    if (!direction) {
        u64 pseudo = 0;
        if (held & HidNpadButton_AnyLeft) pseudo |= HidNpadButton_Left;
        if (held & HidNpadButton_AnyRight) pseudo |= HidNpadButton_Right;
        if (held & HidNpadButton_AnyUp) pseudo |= HidNpadButton_Up;
        if (held & HidNpadButton_AnyDown) pseudo |= HidNpadButton_Down;
        direction = digital_direction(pseudo,repeat->direction);
    }
    if (!ready || !direction || ((held | pressed) & ~arrows)) {
        *repeat = (NavigationRepeat){.blocked = direction && (!ready || ((held | pressed) & ~arrows))};
        return ready ? pressed & ~arrows : 0;
    }
    if (repeat->blocked) return pressed & ~arrows;
    if (direction != repeat->direction) {
        repeat->direction = direction;
        repeat->next = now + GRID_REPEAT_DELAY_NS;
        return direction;
    }
    if (!(direction & repeat_axes) || now < repeat->next) return 0;
    repeat->next = now + GRID_REPEAT_INTERVAL_NS;
    return direction;
}
