// Run with Playwright and Chromium. Every request is intercepted in this test.
const {chromium}=require('playwright');
const fs=require("fs"),path=require("path"),assert=require("node:assert/strict");
(async()=>{
const browser=await chromium.launch({executablePath:process.env.CHROME_BIN||undefined,headless:true,args:['--disable-background-networking']});
try{
for(const width of [320,390,768]){
 const p=await browser.newPage({viewport:{width,height:710},isMobile:true,hasTouch:true});
 const errors=[];p.on('pageerror',e=>errors.push(e.message));
 const demo='Home & Garden <guest>';
 let posts=[],scans=0,polls=0;
 p.setDefaultTimeout(5000);
 await p.route('**/*',async r=>{
   const req=r.request(),u=new URL(req.url());
   if(u.origin!=='http://192.168.4.1')return r.abort();
   if(u.pathname==='/')return r.fulfill({contentType:'text/html',body:fs.readFileSync(path.join(__dirname,'../main/setup.html'),'utf8')});
   if(u.pathname==='/scan'){
     assert.equal(req.headers()['origin'],u.origin);
     assert.equal(req.headers()['x-bridge'],'1');
     scans++;
     if(scans===2)return r.fulfill({json:{networks:[],scanning:false}});
     if(scans===3)return r.fulfill({json:{failed:true,scanning:false}});
     return r.fulfill({json:{scanning:true}});
   }
   if(u.pathname==='/networks'){
     polls++;return r.fulfill({json:{scanning:false,networks:[
       {ssid:demo,rssi:-52,supported:true},{ssid:'Studio',rssi:-72,supported:true},
       {ssid:'Loft',rssi:-82,supported:true},{ssid:'Visitor',rssi:-55,supported:false}
     ]}})
   }
   if(u.pathname==='/wifi'){
     assert.equal(req.headers()['origin'],u.origin);
     posts.push(req.postDataJSON());return r.fulfill({json:{}});
   }
   return r.abort();
 });
 await p.goto('http://192.168.4.1/');
 await p.waitForSelector('.network');
 assert.equal(await p.locator('.network').count(),4);
 assert.equal(await p.locator('.name').first().textContent(),demo);
 assert(await p.locator('.network').last().isDisabled());
 assert(await p.locator('#connect').isDisabled());
 await p.locator('.network').first().tap();
 await p.fill('#key','temporary only');
 assert(await p.locator('#connect').isEnabled());
 assert(await p.evaluate(()=>document.documentElement.scrollWidth<=innerWidth));
 if(process.env.SCREEN_DIR)await p.screenshot({path:path.join(process.env.SCREEN_DIR,'setup-'+width+'.png'),fullPage:true});
 await p.tap('#connect');await p.waitForSelector('#saved');
 assert.deepEqual(posts[0],{ssid:demo,key:'temporary only'});
 await p.reload();await p.waitForSelector('#status:text("No compatible")');
 await p.tap('#refresh');await p.waitForSelector('#status:text("Scan unavailable")');
 await p.tap('#other');await p.fill('#ssid','Hidden network');await p.fill('#key','dummy password');
 await p.tap('#show');assert.equal(await p.getAttribute('#key','type'),'text');
 await p.tap('#connect');await p.waitForSelector('#saved');
 assert.deepEqual(posts[1],{ssid:'Hidden network',key:'dummy password'});
 assert.deepEqual(errors,[]);assert.equal(scans,3);assert.equal(polls,1);
 console.log(width,'portal passed');await p.close();
}
}finally{await browser.close()}
})().catch(e=>{console.error(e.message.slice(0,480));process.exitCode=1});
