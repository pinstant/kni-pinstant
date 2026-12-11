"""Store media composed from the real GPU readback, with a text-free hero."""
from pathlib import Path
from PIL import Image,ImageDraw,ImageFont,ImageFilter
root=Path(__file__).resolve().parent;repo=root.parents[1];out=root/'media';out.mkdir(exist_ok=True)
font_path=r'\\wsl.localhost\Ubuntu\usr\share\fonts\truetype\dejavu\DejaVuSans.ttf'
def font(size):return ImageFont.truetype(font_path,size)
image=Image.open(repo/'build/courtyard/clean.png').convert('RGB')
hero=image.resize((1920,1080),Image.Resampling.LANCZOS).convert('RGBA')
shade=Image.new('RGBA',hero.size);d=ImageDraw.Draw(shade)
for x in range(1920):d.line((x,0,x,1080),fill=(7,15,21,round(120*max(0,1-x/1200))))
hero=Image.alpha_composite(hero,shade);hero.crop((0,230,1920,850)).save(out/'hero.png')
logo=Image.new('RGBA',(1400,300));d=ImageDraw.Draw(logo)
d.text((20,15),'VULKAN',font=font(52),fill='#63ddd0',stroke_width=1)
d.text((14,76),'COURTYARD',font=font(158),fill='#e9f3ef',stroke_width=2,stroke_fill='#0c2026')
logo.resize((1280,274),Image.Resampling.LANCZOS).save(out/'logo.png')
card=hero.resize((1280,720),Image.Resampling.LANCZOS);veil=Image.new('RGBA',card.size);d=ImageDraw.Draw(veil);d.rectangle((0,0,1280,150),fill=(6,17,23,210));card=Image.alpha_composite(card,veil);d=ImageDraw.Draw(card);d.text((28,15),'VULKAN COURTYARD',font=font(55),fill='#e9f3ef');d.text((30,94),'TEXTURES / DEPTH / DYNAMIC SHADOWS',font=font(26),fill='#63ddd0');card.save(out/'card.png')
cover=Image.new('RGBA',(600,900),'#0c1821');shot=hero.resize((960,540),Image.Resampling.LANCZOS);cover.alpha_composite(shot.crop((180,0,780,540)),(0,210));d=ImageDraw.Draw(cover);d.text((35,48),'VULKAN',font=font(36),fill='#63ddd0');d.text((30,100),'COURTYARD',font=font(77),fill='#e9f3ef');d.text((35,806),'NATIVE VULKAN TECH DEMO',font=font(23),fill='#a9c4c4');cover.save(out/'cover.png')
icon=Image.new('RGBA',(512,512),'#10232b');orb=image.crop((360,150,600,390)).resize((512,512),Image.Resampling.LANCZOS);icon.alpha_composite(orb.convert('RGBA'));d=ImageDraw.Draw(icon);d.rounded_rectangle((10,10,502,502),radius=54,outline='#63ddd0',width=5);icon.save(out/'icon.png')
print('Wrote',out)
