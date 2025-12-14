/*
Simple DroidScript app to configure ESP32 sender over Bluetooth (CSV protocol).
*/

const PIN_COUNT = 9;
let bt = null;
let controls = []; 
let statusTxt;

function OnStart() {
    app.PreventScreenLock(true);

    let lay = app.CreateLayout("linear", "VCenter,FillXY");
    app.AddLayout(lay);

    statusTxt = app.CreateText("Status: idle", 1, 0.06);
    lay.AddChild(statusTxt);

    let btnRow = app.CreateLayout("linear", "Horizontal,FillX");
    lay.AddChild(btnRow);

    let btnConnect = app.CreateButton("Connect", 0.3, 0.08);
    btnConnect.SetOnTouch(OnConnect);
    btnRow.AddChild(btnConnect);

    let btnRefresh = app.CreateButton("Refresh", 0.3, 0.08);
    btnRefresh.SetOnTouch(OnRefresh);
    btnRow.AddChild(btnRefresh);

    let btnSave = app.CreateButton("Save", 0.3, 0.08);
    btnSave.SetOnTouch(OnSave);
    btnRow.AddChild(btnSave);

    // header row
    let hdr = app.CreateLayout("linear", "Horizontal,FillX");
    lay.AddChild(hdr);
    hdr.AddChild(app.CreateText("Pin", 0.15));
    hdr.AddChild(app.CreateText("Mode", 0.25));
    hdr.AddChild(app.CreateText("ID", 0.15));
    hdr.AddChild(app.CreateText("Inv", 0.15));
    hdr.AddChild(app.CreateText("Color", 0.25));

    // create controls
    for (let i=0; i<PIN_COUNT; i++) {
        let row = app.CreateLayout("linear", "Horizontal,FillX");
        lay.AddChild(row);

        row.AddChild(app.CreateText("P"+i, 0.15));

        let sp = app.CreateSpinner("None|Button|Axis", 0.25, 0.06);
        let idEdit = app.CreateTextEdit("0", 0.15, 0.06);
        let chk = app.CreateCheckBox("", 0.15);
        let col = app.CreateSpinner("None|Red|Green|Blue", 0.25, 0.06);

        row.AddChild(sp);
        row.AddChild(idEdit);
        row.AddChild(chk);
        row.AddChild(col);

        controls.push({ mode:sp, id:idEdit, inv:chk, col:col });
    }

    // Bluetooth
    bt = app.CreateBluetoothSerial();
    if (!bt) {
        statusTxt.SetText("Status: Bluetooth not available");
    } else {
        // Correct callback for DroidScript
        bt.SetOnReceive(OnBtData);

        statusTxt.SetText("Status: ready");
    }
}

function OnConnect() {
    if (!bt) return;

    statusTxt.SetText("Status: connecting...");

    bt.Connect("ESP_C", function(ok) {
        if (ok) {
            statusTxt.SetText("Status: connected");
            setTimeout(RequestMap, 200);
        } else {
            statusTxt.SetText("Status: connect failed");
        }
    });
}

function RequestMap() {
    if (!bt) return;
    statusTxt.SetText("Status: requesting map...");
    bt.Write("GET_MAP\n");
}

function OnRefresh() {
    RequestMap();
}

function OnSave() {
    if (!bt) { statusTxt.SetText("Status: BT not ready"); return; }

    let csvParts = [];

    for (let i=0; i<PIN_COUNT; i++) {
        let c = controls[i];

        let mode = c.mode.GetText();
        let modeVal = (mode=="Button") ? 1 : (mode=="Axis") ? 2 : 0;

        let id = parseInt(c.id.GetText()) || 0;
        let inv = c.inv.GetChecked() ? 1 : 0;

        let colText = c.col.GetText();
        let colVal = (colText=="Red") ? 1 :
                     (colText=="Green") ? 2 :
                     (colText=="Blue") ? 3 : 0;

        csvParts.push(modeVal + "," + id + "," + inv + "," + colVal);
    }

    bt.Write(csvParts.join(";") + "\n");
    statusTxt.SetText("Status: sent save");
}

function OnBtData(data) {
    let s = data.trim();
    if (!s) return;

    if (s.indexOf(",") !== -1) {
        ParseAndApplyCSV(s);
        statusTxt.SetText("Status: map updated");
    } else if (s=="OK") {
        statusTxt.SetText("Status: save OK");
    } else if (s=="ERR") {
        statusTxt.SetText("Status: save ERR");
    } else {
        statusTxt.SetText("Status: data: "+s);
    }
}

function ParseAndApplyCSV(csv) {
    let parts = csv.split(";");

    for (let i=0; i<PIN_COUNT && i<parts.length; i++) {
        let p = parts[i].split(",");
        if (p.length < 4) continue;

        let modeVal = parseInt(p[0]) || 0;
        let idVal = parseInt(p[1]) || 0;
        let invVal = parseInt(p[2]) !== 0;
        let colVal = parseInt(p[3]) || 0;

        // Spinner must select by TEXT, not index
        controls[i].mode.SetText( modeVal==0 ? "None" :
                                  modeVal==1 ? "Button" : "Axis" );

        controls[i].id.SetText(String(idVal));
        controls[i].inv.SetChecked(invVal);

        controls[i].col.SetText(colVal==0 ? "None" :
                                colVal==1 ? "Red" :
                                colVal==2 ? "Green" : "Blue");
    }
}
