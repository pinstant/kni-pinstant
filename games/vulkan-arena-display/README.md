# Vulkan pool arena display check

Private diagnostic for a person to look at: it fills the kernel's first GPU
buffer-object arena, then shows two 1280x720 scanout buffers from the second
arena (`0x1C000000` + 256 MB), flipped every frame.

On screen: eight colour bars across the top three fifths (white, yellow,
cyan, green, magenta, red, blue, black, left to right); below a white line,
a dark blue band with an orange three-digit seconds counter on the left and
a white square moving left and right, four seconds each way.

It ends on any key, pad button or mouse button, or after ten minutes, and
logs `ARENADISPLAY END reason=... commit_errors=0`. No game data.
