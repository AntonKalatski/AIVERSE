// Native MARKUP frame identity and asynchronous status-read fence.
// A new foreground RPC invalidates every earlier status/frame read, even
// if that read resolves only after the foreground RPC has completed.
export function markupFrameKey(frame:{epoch?:string;serial?:string}|null|undefined):string|null {
  return frame?.epoch&&frame.serial?JSON.stringify([frame.epoch,frame.serial]):null;
}
export class MarkupPollFence {
  private revision=0;
  token():number{return this.revision;}
  invalidate():void{++this.revision;}
  accepts(token:number):boolean{return token===this.revision;}
}
