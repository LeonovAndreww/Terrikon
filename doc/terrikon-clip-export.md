# Clip subtitles

MKV can keep overlapping text cues and ASS/SSA styling. If Terrikon
detects overlapping cues, it chooses MKV when the format is automatic.
If you explicitly choose MP4, it asks you to choose MKV instead. Picture
subtitles are not included.

For fast exports from long videos, Terrikon seeks to 90 seconds before the
start of the clip instead of reading from the beginning. A cue that began
earlier and is still on screen can be missed, even when the export shows
no warning. Check the exported subtitles if the source has unusually
long cues. If possible, choose a start closer to the beginning of the cue.

"Some subtitle timing could not be verified" means the check could not
finish, a cue was missing timing, or an active cue was found near or
before the start of the look-back window. It is not shown merely because a clip
starts late in the video.
