// SPDX-License-Identifier: GPL-3.0-or-later
// Bitmap glyphs are uploaded after the board in the same read-only SSBO.
uint glyph(int c) {return board.cell[1024+clamp(c,0,127)];}
float letter(vec2 p,int c,float s) { ivec2 q=ivec2(floor(p/s)); if(any(lessThan(p,vec2(0)))||q.x>=3||q.y>=5)return 0.;return float((glyph(c)>>uint(q.y*3+q.x))&1u);}
