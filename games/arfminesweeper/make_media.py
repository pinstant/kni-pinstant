"""Create package art from the port's actual GPU-rendered board capture."""
from pathlib import Path
from PIL import Image,ImageDraw,ImageFont,ImageOps
ROOT=Path(__file__).resolve().parents[2]
out=Path(__file__).parent/'media';out.mkdir(exist_ok=True)
capture=Image.open(ROOT/'build/arfminesweeper/host-30.png').convert('RGB')
font_path='C:/Windows/Fonts/seguisb.ttf'
def font(n):return ImageFont.truetype(font_path,n)
sizes={'icon':(512,512),'hero':(1920,620),'card':(1280,720),'cover':(600,900)}
for name,(w,h) in sizes.items():
    im=Image.new('RGB',(w,h),'#142b38');d=ImageDraw.Draw(im)
    if name=='icon':
        d.rounded_rectangle((70,70,442,442),radius=55,fill='#e6f0eb')
        d.line((211,160,211,350),fill='#234252',width=18)
        d.polygon([(220,158),(350,158),(310,253),(220,253)],fill='#ffc356')
        d.rounded_rectangle((160,350,310,368),radius=9,fill='#234252')
    elif name=='hero':
        # A text-free widescreen backdrop. The OS places the wordmark itself.
        board=ImageOps.fit(capture.crop((224,116,776,668)),(1000,1000),method=Image.Resampling.LANCZOS)
        im.paste(board,(w-1000,(h-1000)//2))
        fade=Image.new('RGBA',(w,h));fd=ImageDraw.Draw(fade)
        for x in range(w):
            alpha=255 if x<w-1000 else max(0,255-(x-(w-1000))*255//450)
            fd.line((x,0,x,h),fill=(20,43,56,alpha))
        im=Image.alpha_composite(im.convert('RGBA'),fade).convert('RGB')
        im.save(out/'hero-v2.png');continue
    else:
        board=capture.crop((224,116,776,668))
        side=min(int(w*.74),int(h*.68));board=ImageOps.fit(board,(side,side))
        im.paste(board,((w-side)//2,h-side-30))
        d.text((w//2,28),'ARF',font=font(max(32,w//22)),fill='#75efd8',anchor='mt')
        d.text((w//2,28+max(32,w//22)+5),'MINESWEEPER',font=font(max(36,w//15)),fill='#edf5f1',anchor='mt')
    im.save(out/(name+'.png'))
logo=Image.new('RGBA',(1200,300));d=ImageDraw.Draw(logo)
d.text((600,15),'ARF',font=font(72),fill='#75efd8',anchor='mt')
d.text((600,95),'MINESWEEPER',font=font(132),fill='#edf5f1',anchor='mt')
logo.save(out/'logo.png')
