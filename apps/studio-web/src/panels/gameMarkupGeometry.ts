// Actual centered SVG image rectangle, not the surrounding dock or letterbox.
export function gameMarkupPoint(box:{left:number;top:number;width:number;height:number},
  width:number,height:number,x:number,y:number,clamp:boolean):[number,number]|null {
  if(![box.left,box.top,box.width,box.height,width,height,x,y].every(Number.isFinite)||
    box.width<=0||box.height<=0||width<=0||height<=0)return null;
  const scale=Math.min(box.width/width,box.height/height),w=width*scale,h=height*scale;
  if(!Number.isFinite(scale)||w<=0||h<=0)return null;
  const u=(x-box.left-(box.width-w)/2)/w,v=(y-box.top-(box.height-h)/2)/h;
  if(!Number.isFinite(u)||!Number.isFinite(v)||(!clamp&&(u<0||u>1||v<0||v>1)))return null;
  return [Math.max(0,Math.min(1,u)),Math.max(0,Math.min(1,v))];
}
