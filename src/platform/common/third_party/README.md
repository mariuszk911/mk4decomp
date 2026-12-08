# third_party

- `stb_vorbis.c` - Ogg Vorbis decoder, v1.25, Sean Barrett et al. Public domain
  (dual-licensed MIT / Unlicense, see the end of the file). Upstream:
  https://github.com/nothings/stb/blob/master/stb_vorbis.c
  SHA-256 `97a8febc738e6a29fafc8d8bc557c7f17ad3db7ba6544485f59395cc6008b764`.
  Unmodified. Used only by `../music_decoder.c` (optional CD-track music). One file, no
  dependencies beyond libc/libm. Float decoder; an integer one (Tremor) can
  replace it behind `music_decoder.c` if a target's FPU is too slow.
