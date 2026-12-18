// The Deluge grid on the landing page: a 16 x 8 grid with a playhead, and the half the Push
// shows outlined, switching halves as the playhead crosses. It holds still until the pointer is on it
// or its button is pressed. No network calls, nothing stored.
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

  var demo = pads.closest('[data-grid-demo]');
  var step = 0, timer = null, held = false;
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
    toggle.textContent = on ? 'Pause the pad grid' : 'Play the pad grid';
  }

  draw();
  set(false);
  var still = window.matchMedia && window.matchMedia('(prefers-reduced-motion: reduce)').matches;
  if (demo && !still) {
    demo.addEventListener('pointerenter', function (e) { if (e.pointerType === 'mouse' && !held) play(); });
    demo.addEventListener('pointerleave', function (e) { if (e.pointerType === 'mouse' && !held) pause(); });
  }
  if (toggle) toggle.addEventListener('click', function () {
    if (timer) { held = false; pause(); } else { held = true; play(); }
  });
})();
