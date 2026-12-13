// Bus R settings: one setting, the afternoon traffic offset in minutes.
// Hand-rolled config page (no Clay dependency): a data-URI HTML page
// with a slider from -5 to +15. The value is kept in localStorage on
// the phone and sent to the watch, which persists it on-device.

var OFFSET_KEY = 'busRTrafficOffset';

function getOffset() {
  var value = parseInt(localStorage.getItem(OFFSET_KEY), 10);
  if (isNaN(value)) {
    return 0;
  }
  return Math.max(-5, Math.min(15, value));
}

function sendOffset(value) {
  Pebble.sendAppMessage(
    { TrafficOffset: value },
    function() { console.log('Traffic offset sent: ' + value); },
    function(e) { console.log('Traffic offset send failed: ' + JSON.stringify(e)); }
  );
}

Pebble.addEventListener('ready', function() {
  // Re-send the saved offset so the watch and phone agree after a
  // reinstall or watch reset.
  sendOffset(getOffset());
});

Pebble.addEventListener('showConfiguration', function() {
  var current = getOffset();
  var html =
    '<!DOCTYPE html><html><head><meta charset="utf-8">' +
    '<meta name="viewport" content="width=device-width, initial-scale=1">' +
    '<title>Bus R Settings</title>' +
    '<style>body{font-family:-apple-system,Helvetica,Arial,sans-serif;' +
    'margin:24px;color:#222}h1{font-size:20px}' +
    'input[type=range]{width:100%}#val{font-size:28px;font-weight:bold;' +
    'text-align:center;margin:12px 0}' +
    'button{width:100%;padding:14px;font-size:17px;border:0;' +
    'border-radius:8px;background:#f5d76e;color:#000;font-weight:bold}' +
    'p{color:#555;font-size:14px;line-height:1.4}</style></head><body>' +
    '<h1>Bus R Settings</h1>' +
    '<p><strong>Afternoon traffic offset (minutes)</strong></p>' +
    '<p>Shifts the estimated afternoon stop times and the drop-off ' +
    'countdown. Use a positive number on bad-traffic days. ' +
    'Morning times never change.</p>' +
    '<div id="val"></div>' +
    '<input type="range" id="offset" min="-5" max="15" step="1" value="' +
    current + '">' +
    '<p style="display:flex;justify-content:space-between">' +
    '<span>-5</span><span>0</span><span>+15</span></p>' +
    '<button id="save">Save</button>' +
    '<script>' +
    'var slider=document.getElementById("offset");' +
    'var val=document.getElementById("val");' +
    'function show(){var v=parseInt(slider.value,10);' +
    'val.textContent=(v>0?"+":"")+v+" min";}' +
    'slider.addEventListener("input",show);show();' +
    'document.getElementById("save").addEventListener("click",function(){' +
    'var v=parseInt(slider.value,10);' +
    'document.location="pebblejs://close#"+' +
    'encodeURIComponent(JSON.stringify({TrafficOffset:v}));});' +
    '</script></body></html>';
  Pebble.openURL('data:text/html,' + encodeURIComponent(html));
});

Pebble.addEventListener('webviewclosed', function(e) {
  if (!e.response) {
    return;
  }
  try {
    var config = JSON.parse(decodeURIComponent(e.response));
    if (typeof config.TrafficOffset === 'number') {
      var value = Math.max(-5, Math.min(15, config.TrafficOffset));
      localStorage.setItem(OFFSET_KEY, String(value));
      sendOffset(value);
    }
  } catch (err) {
    console.log('Config parse failed: ' + err);
  }
});
