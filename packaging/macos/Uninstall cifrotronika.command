#!/bin/bash
set -u

CONFIRM=$(osascript <<'APPLESCRIPT' 2>/dev/null
try
    set r to display dialog "Remove cifrotronika VST3 plugin and Standalone app from this Mac?" & return & return & "Удалить VST3-плагин и приложение cifrotronika с этого Mac?" buttons {"Cancel", "Uninstall"} default button "Uninstall" with title "Uninstall cifrotronika" with icon caution
    return button returned of r
on error
    return "Cancel"
end try
APPLESCRIPT
)

if [ "$CONFIRM" != "Uninstall" ]; then
    exit 0
fi

DELETE_DATA=$(osascript <<'APPLESCRIPT' 2>/dev/null
try
    set r to display dialog "Do you also want to delete your Tape Profiles database (.tpdb) and license files?" & return & return & "Удалить также базу профилей ленты (.tpdb) и файлы лицензий?" buttons {"Keep Profiles & Licenses", "Delete Profiles & Licenses"} default button "Keep Profiles & Licenses" with title "Uninstall cifrotronika — User Data" with icon note
    return button returned of r
on error
    return "Keep Profiles & Licenses"
end try
APPLESCRIPT
)

# Remove user-owned plugin copies if present
rm -rf "$HOME/Library/Audio/Plug-Ins/VST3/cifrotronika.vst3"

# Remove system-wide plugin and app (ask admin privileges if needed)
SYS_TARGETS=()
[ -e "/Library/Audio/Plug-Ins/VST3/cifrotronika.vst3" ] && SYS_TARGETS+=("/Library/Audio/Plug-Ins/VST3/cifrotronika.vst3")
[ -e "/Applications/cifrotronika.app" ] && SYS_TARGETS+=("/Applications/cifrotronika.app")

if [ ${#SYS_TARGETS[@]} -gt 0 ]; then
    CMD="rm -rf"
    for p in "${SYS_TARGETS[@]}"; do
        CMD="$CMD '$p'"
    done
    if ! rm -rf "${SYS_TARGETS[@]}" 2>/dev/null; then
        osascript -e "do shell script \"$CMD\" with administrator privileges" 2>/dev/null || true
    fi
fi

if [ "$DELETE_DATA" = "Delete Profiles & Licenses" ]; then
    rm -rf "$HOME/Documents/cifrotronika"
    rm -rf "$HOME/Library/DakMega/cifrotronika"
    rm -rf "$HOME/Library/Application Support/DakMega/cifrotronika"
    rm -f "$HOME/Library/Application Support/cifrotronika.settings"
    if [ -e "/Library/Application Support/DakMega/cifrotronika" ]; then
        if ! rm -rf "/Library/Application Support/DakMega/cifrotronika" 2>/dev/null; then
            osascript -e "do shell script \"rm -rf '/Library/Application Support/DakMega/cifrotronika'\" with administrator privileges" 2>/dev/null || true
        fi
    fi
fi

osascript -e 'display dialog "cifrotronika has been uninstalled." & return & return & "Удаление cifrotronika завершено." buttons {"OK"} default button "OK" with title "Uninstall cifrotronika"' >/dev/null 2>&1 || true
