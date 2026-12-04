// Return after an external app exits to stock Home. RemoteNow also reports
// temporary Home states while launching apps/inputs; those must be ignored.
class HomeReturnMonitor {
  constructor(router,options={}) {
    this.router=router;this.busy=options.busy||(()=>false);this.onHome=options.onHome;
    this.WebSocket=options.WebSocket;this.timer=null;this.socket=null;this.stopped=false;
    this.external=false;this.launch=null;this.source=false;this.state=null;
    this.generation=0;this.checking=null;this.deferred=null;
  }
  invalidate() {
    this.generation++;this.deferred=null;
    clearTimeout(this.timer);this.timer=null;
  }
  resetConnection() {
    this.invalidate();
    this.external=false;this.launch=null;this.source=false;this.state=null;
  }
  eligible(generation) {
    return generation===this.generation&&!this.stopped&&this.state==='remote_launcher'&&
      this.external&&!this.source&&!this.launch&&!this.busy();
  }
  observe(message) {
    if (this.stopped||!message||typeof message!=='object') return;
    if (message.t==='intent') {
      if(message.kind!=='source'&&message.kind!=='launch')return;
      this.invalidate();this.external=false;
      this.source=message.kind==='source';
      this.launch=this.source?null:{id:String(message.appId),at:Date.now()};
      return;
    }
    if (!['tvstate','hello'].includes(message.t)) return;
    if(message.t==='hello'){
      this.resetConnection();
      if(message.connected!==true||message.stateKnown!==true||message.stateCurrentConnection!==true||
         message.state!=='app')return;
    } else if(message.connected===false||message.stateKnown===false||message.stateCurrentConnection===false){
      this.resetConnection();return;
    }
    if(message.state!==this.state||message.state==='app')this.invalidate();
    this.state=message.state;
    if(message.state==='app') {
      const id=String(message.appId);
      if(this.launch&&id===this.launch.id)this.launch=null;
      this.external=!this.source&&id!==''&&id!=='undefined'&&id!=='null'&&id!=='arcglass-launcher';
      return;
    }
    if(message.state!=='remote_launcher'){this.external=false;return;}
    if(this.launch&&Date.now()-this.launch.at>20000)this.launch=null;
    const generation=this.generation;
    if(!this.eligible(generation)||this.timer||this.checking===generation)return;
    this.timer=setTimeout(()=>{this.timer=null;void this.check(generation);},800);
  }
  async check(generation=this.generation) {
    if(!this.eligible(generation))return;
    if(this.checking!==null){
      if(this.checking!==generation)this.deferred=generation;
      return;
    }
    this.checking=generation;
    try {
      // gettvstate has no response on this firmware. The candidate is an
      // actual WS notification; confirm the bridge has not since changed it.
      const state=await this.router.json(this.router.bridge+'/api/state',2500);
      if(!state.ok||state.connected===false||state.stateCurrentConnection===false||state.stateKnown===false||
        state.state!=='remote_launcher'||!this.eligible(generation))return;
      // ArcGlass can already be foreground with Sources/gallery open; preserve it.
      const foreground=await this.router.foreground();
      if(foreground===false&&this.eligible(generation)){this.external=false;this.onHome();}
    } catch {} // State/bridge unavailable: never steal focus on a guess.
    finally {
      this.checking=null;
      const next=this.deferred;this.deferred=null;
      if(next!==null&&this.eligible(next))void this.check(next);
    }
  }
  start() {
    if(this.stopped)return;
    const WS=this.WebSocket||require('ws');
    const socket=new WS(this.router.bridge.replace(/^http/,'ws')+'/ws',{perMessageDeflate:false});
    this.socket=socket;
    socket.on('message',data=>{if(this.socket===socket){try{this.observe(JSON.parse(data));}catch{}}});
    socket.on('error',()=>{});
    socket.on('close',()=>{if(this.socket!==socket)return;this.socket=null;this.resetConnection();if(!this.stopped)this.reconnect=setTimeout(()=>this.start(),2000);});
  }
  stop() {this.stopped=true;this.resetConnection();clearTimeout(this.reconnect);this.socket?.terminate();this.router.disconnect?.();}
}
module.exports={HomeReturnMonitor};
