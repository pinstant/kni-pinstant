"""Rasterize DejaVu Sans to a compact atlas; runtime does not need a font library."""
from pathlib import Path
import hashlib,argparse
from PIL import Image,ImageDraw,ImageFont
root=Path(__file__).resolve().parent
p=argparse.ArgumentParser();p.add_argument('--font',type=Path,default=Path(r'\\wsl.localhost\Ubuntu\usr\share\fonts\truetype\dejavu\DejaVuSans.ttf'));a=p.parse_args()
font=ImageFont.truetype(str(a.font),40);atlas=Image.new('L',(1024,512));draw=ImageDraw.Draw(atlas);adv=[]
for i in range(96):
    ch=chr(i+32);draw.text(((i%16)*64+2,(i//16)*64),ch,font=font,fill=255);adv.append(round(font.getlength(ch)/2))
pixels=atlas.tobytes();rle=[];i=0
while i<len(pixels):
    n=1
    while i+n<len(pixels) and pixels[i+n]==pixels[i] and n<255:n+=1
    rle.extend([n,pixels[i]]);i+=n
header='/* Generated from DejaVu Sans. See FONT-LICENSE. Font SHA256 '+hashlib.sha256(a.font.read_bytes()).hexdigest()+' */\n'
header+='static const unsigned char court_font_advance[]={'+','.join(map(str,adv))+'};\n'
header+='static const unsigned char court_font_rle[]={\n'+'\n'.join(','.join(str(v) for v in rle[i:i+32])+',' for i in range(0,len(rle),32))+'\n};\n'
(root/'src/court_font.h').write_text(header);print('Font atlas:',len(pixels),'pixels,',len(rle),'RLE bytes')
