// The Deluge grid on the landing page: a 16 x 8 grid with a playhead, and the half the Push
// shows outlined, switching halves as the playhead crosses. Decoration only (aria-hidden).
// No network calls, nothing stored.
(function () {
  var pads = document.getElementById('pads');
  var toggle = document.getElementById('pads-toggle');
  if (!pads) return;

  var cols = 16, rows = 8;
  // A fixed pattern of notes: row, column.
  var notes = [[7,0],[7,4],[7,8],[7,12],[6,2],[6,10],[5,6],[5,14],[3,3],[3,11],[2,7],[1,5],[1,13],[0,15],[4,9]];
  var cells = [];
  for (var r = 0; r < rows; r++) {
    for (var c = 0; c < cols; c++) {
      var s = document.createElement('span');
      pads.appendChild(s);
      cells.push(s);
    }
  }
  notes.forEach(function (n) { cells[n[0] * cols + n[1]].classList.add('note'); });

  var step = 0, timer = null;
  function draw() {
    for (var r = 0; r < rows; r++) {
      for (var c = 0; c < cols; c++) cells[r * cols + c].classList.toggle('head', c === step);
    }
    pads.classList.toggle('right', step >= 8);
  }
  function tick() { step = (step + 1) % cols; draw(); }
  function play() { if (!timer) timer = setInterval(tick, 240); set(true); }
  function pause() { clearInterval(timer); timer = null; set(false); }
  function set(on) {
    if (!toggle) return;
    toggle.textContent = on ? 'Pause the grid' : 'Play the grid';
    toggle.setAttribute('aria-pressed', on ? 'false' : 'true');
  }

  draw();
  var still = window.matchMedia && window.matchMedia('(prefers-reduced-motion: reduce)').matches;
  if (still) set(false); else play();
  if (toggle) toggle.addEventListener('click', function () { timer ? pause() : play(); });
})();
