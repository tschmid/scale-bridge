// Local browser test. Intercept every request, including calls for remote assets.
const { chromium } = require("playwright");
const assert = require("node:assert/strict");
const fs = require("node:fs");
const path = require("node:path");

async function check(browser, width) {
  const page = await browser.newPage({ viewport: { width, height: 840 } });
  const state = {
    mode: "setup", armed: false, live: false, clock: true, wifi: true,
    lb: false, radio: "Standby", scale: "", candidate: "FF:03:00:00:00:01",
    people: [], rows: []
  };
  const errors = [], dialogs = [];
  page.on("pageerror", e => errors.push(e.message));
  page.on("dialog", dialog => { dialogs.push(dialog.message()); return dialog.accept(); });
  page.setDefaultTimeout(6000);
  await page.route("**/*", route => {
    const req = route.request(), url = new URL(req.url());
    if (url.origin !== "https://scale-standalone.local") return route.abort();
    if (url.pathname === "/") return route.fulfill({
      contentType: "text/html", body: fs.readFileSync(path.join(__dirname,"../main/index.html"))
    });
    if (url.pathname === "/state") return route.fulfill({ json: state });
    if (url.pathname !== "/action") return route.abort();
    const body = req.postDataJSON();
    assert.equal(req.headers()["x-bridge"],"1");
    switch (body.op) {
      case "login": state.mode = "admin"; break;
      case "pair": state.scale = body.address; break;
      case "profile":
        assert.equal(body.id,-1);
        state.people.push({...body,id:0,active:true,linked:false});
        break;
      case "link": state.mode = "garmin"; state.name = state.people[body.id].name; break;
      case "garmin":
        if (!body.code) state.mode = "mfa";
        else {state.people[0].linked = true; state.mode = "login";}
        break;
      case "arm": state.armed = !!body.value; state.live = false; break;
      case "live": state.live = !!body.value; break;
      case "assign": state.rows[0].pid = body.id; state.rows[0].stage = 2; break;
      default: throw Error("Unexpected operation " + body.op);
    }
    return route.fulfill({json:{}});
  });
  const click = name => page.getByRole("button",{name,exact:true}).click();
  const fill = (name,value) => page.fill('input[name="'+name+'"]',value);
  await page.goto("https://scale-standalone.local/");
  await fill("code","dummy");
  await fill("password","test-only-password");
  await click("Create administrator");
  await click("Pair a scale");
  await click("Pair "+state.candidate);
  await page.waitForSelector('text=Paired address · FF:03:00:00:00:01');
  await click("Home");
  await click("Set up profiles");
  await page.getByText("Add a person",{exact:true}).click();
  await fill("name","Casey");
  await fill("dob","1990-01-01");
  await fill("height","168");
  await page.selectOption('[name="sex"]',"Female");
  await fill("low","60");
  await fill("high","70");
  await click("Save profile");
  await click("Link Garmin");
  await fill("email","demo@example.org");
  await fill("password","test-only-garmin");
  await click("Link account");
  await fill("code","123456");
  await click("Verify");
  await fill("password","test-only-password");
  await click("Sign in");
  const count = dialogs.length;
  await click("Start collecting");
  await page.waitForSelector('button:text("Enable uploads")');
  assert.equal(dialogs.length,count);
  state.rows.push({id:1,ts:1797292800,kg:71.25,ohms:0,pid:-1,stage:1});
  await click("History");
  await click("Review (1)");
  await page.selectOption("[name=person]","0");
  await click("Assign");
  await page.waitForSelector('p:text("No readings")');
  await click("Home");
  await click("Enable uploads");
  await page.waitForSelector("text=Uploads on");
  assert(state.live);
  assert.equal(state.rows[0].pid,0);
  assert(await page.evaluate(()=>document.documentElement.scrollWidth<=innerWidth));
  assert.deepEqual(errors,[]);
  await page.close();
  console.log(width,"dashboard passed");
}

(async()=>{
  const browser=await chromium.launch({executablePath:process.env.CHROME_BIN||undefined,headless:true});
  try { for(const width of [390,1160]) await check(browser,width); }
  finally {await browser.close();}
})().catch(e=>{console.error(e.message.slice(0,500));process.exitCode=1});
