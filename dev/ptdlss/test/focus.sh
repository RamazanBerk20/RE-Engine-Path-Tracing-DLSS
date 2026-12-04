# focus.sh: sourced by the test scripts that send input. game_focused succeeds only while the focused window is a
# Resident Evil game, so keys and mouse moves never land in another program the owner is using (on KDE Wayland
# xdotool sees the game's XWayland window; a native window gives no name, which counts as "not the game").
game_focused() {
    local name
    name=$(xdotool getactivewindow getwindowname 2>/dev/null)
    [[ "$name" =~ RESIDENT\ EVIL|Resident\ Evil|BIOHAZARD ]] && return 0
    echo "input skipped: the game does not have focus (focused: ${name:-a window xdotool cannot name})" >&2
    return 1
}
