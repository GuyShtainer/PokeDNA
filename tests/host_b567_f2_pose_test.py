#!/usr/bin/env python3
"""B567 f2-3: no pose of the summary portrait puts an opaque pixel outside its frame.

Compiles the POSE-PURE block of source/pdna_summary.c on the host and draws every family
(0-9) at t 0..40 with tall, wide, small and corner pictures.  `--mutant` removes the dy
limit and must go RED.
"""
import pathlib, subprocess, sys, tempfile

ROOT = pathlib.Path(__file__).resolve().parent.parent
MAIN = r'''
static uint16_t pic[64 * 64];
static int bad, checked, moved;
static void draw(const char* what, int sw, int sh, int x0, int y0, int w, int h) {
  memset(pic, 0, sizeof pic);
  for (int y = y0; y < y0 + h; y++) for (int x = x0; x < x0 + w; x++) pic[y * sw + x] = 0x8001;
  PortraitFree f; portrait_free(pic, sw, sh, &f);
  for (int fam = 0; fam < 10; fam++) for (int t = 0; t <= 40; t++) {
    int wx, sy, dx, dy;
    portrait_params(fam, t, &wx, &sy, &dx, &dy);
    const int rwx = wx, rsy = sy, rdx = dx, rdy = dy;
    int inside = 1;                                  /* was the raw pose already inside? */
    for (int pass = 0; pass < 2; pass++) {
      if (pass) { portrait_limit(&f, sw, sh, &wx, &sy, &dx, &dy); }
      const int iw = wx * sw / 64, ih = sy * sh / 64;
      const int left = 46 - iw / 2 + dx, top = 78 + dy - ih;
      int out = 0;
      for (int r = 0; r < ih; r++) for (int k = 0; k < iw; k++)
        if (pic[(r * sh / ih) * sw + k * sw / iw] & 0x8000) {
          const int X = left + k, Y = top + r;
          if (X < 12 || X > 79 || Y < 14 || Y > 77) out++;
        }
      if (!pass) inside = !out;
      else {
        checked++;
        if (out) { if (bad++ < 5) printf("OUT %s fam %d t %d: %d px (wx %d sy %d dx %d dy %d)\n", what, fam, t, out, wx, sy, dx, dy); }
        if (inside && (wx != rwx || sy != rsy || dx != rdx || dy != rdy)) { if (bad++ < 5) printf("CHANGED a pose that was inside: %s fam %d t %d\n", what, fam, t); }
        if (wx != 64 || sy != 64 || dx || dy) moved++;
      }
    }
  }
}
int main(void) {
  draw("tall 64", 64, 64, 30, 0, 4, 64);
  draw("wide 64", 64, 64, 0, 40, 64, 8);
  draw("full 64", 64, 64, 0, 0, 64, 64);
  draw("small 64", 64, 64, 28, 28, 8, 8);
  draw("top-left", 64, 64, 0, 0, 20, 20);
  draw("bottom-right", 64, 64, 44, 44, 20, 20);
  draw("feet", 64, 64, 8, 20, 48, 44);
  draw("gb 56", 56, 56, 0, 0, 56, 56);
  draw("gb 40", 40, 40, 4, 8, 32, 32);
  draw("empty", 64, 64, 0, 0, 0, 0);
  printf("%d poses, %d still moving, %d bad\n", checked, moved, bad);
  return bad || moved < checked / 4;
}
'''

def main():
    src = (ROOT / "source/pdna_summary.c").read_text()
    a = src.index("POSE-PURE BEGIN")
    a = src.index("*/", a) + 2
    b = src.index("/* POSE-PURE END */")
    block = src[a:b]
    if "--mutant" in sys.argv:
        for line in ("  if (*dy < ih - 64 - a) *dy = ih - 64 - a;\n", "  if (*dy > ih - b) *dy = ih - b;\n"):
            assert line in block
            block = block.replace(line, "")
    with tempfile.TemporaryDirectory() as d:
        c = pathlib.Path(d) / "pose.c"
        c.write_text("#include <stdio.h>\n#include <stdint.h>\n#include <string.h>\n" + block + MAIN)
        exe = str(pathlib.Path(d) / "pose")
        subprocess.run(["cc", "-std=c11", "-Wall", "-o", exe, str(c)], check=True)
        r = subprocess.run([exe])
    print("host_b567_f2_pose_test:", "ok" if r.returncode == 0 else "FAIL")
    return r.returncode

if __name__ == "__main__":
    sys.exit(main())
