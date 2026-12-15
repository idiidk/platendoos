# timing

Writes to the log how long each step of an analysis took.

<ModInfo name="timing" group="Analysis" />

Each analysed track's log line gets its stages, for example:

```text
load→analysis 4.1s; #1 audio+beats+waveform 5.6s, phrase 1.2s, key 0.8s, similarity 1.9s+
```

`#1`, `#2` count the analyses of the track (rekordbox sometimes analyses a loaded track twice). Use it with
[spotifydl](./spotifydl) to see where a slow load spent its time; see [Loading a track](/guides/loading-a-track).
Turn it off with `timing=0` (restart).
