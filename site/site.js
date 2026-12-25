// The Deluge grid on the landing page: a 16 x 8 grid with a playhead, and the half the Push
// shows outlined, switching halves as the playhead crosses. It holds still until the pointer is on it
// or its button is pressed. A click on a pad turns its step on or off, as on the Deluge; a reload puts the pattern
// back. No network calls, nothing stored.
(function () {
  var pads = document.getElementById('pads');
  var toggle = document.getElementById('pads-toggle');
  var pos = document.getElementById('pads-pos');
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
    // In the HDMI screen's words: a bar of 16 steps is 4 beats, and the Push shows columns 1 to 8 or 9 to 16
    if (pos) pos.textContent = 'BAR.BEAT 1.' + ((step >> 2) + 1) + '   PUSH: COLUMNS ' + (step >= 8 ? '9 TO 16' : '1 TO 8');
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
  pads.addEventListener('click', function (e) {
    if (e.target.parentNode === pads) e.target.classList.toggle('note');
  });
  if (toggle) toggle.addEventListener('click', function () {
    if (timer) { held = false; pause(); } else { held = true; play(); }
  });
})();

// The sounds: each waveform fills as its player goes, and starting one stops the others. The players work without this.
(function () {
  var players = Array.prototype.slice.call(document.querySelectorAll('.clip audio'));
  players.forEach(function (player) {
    var wave = player.parentNode.querySelector('.clip__wave');
    player.addEventListener('timeupdate', function () {
      if (wave && player.duration) wave.style.setProperty('--at', player.currentTime / player.duration);
    });
    player.addEventListener('play', function () {
      players.forEach(function (other) { if (other !== player) other.pause(); });
    });
  });
})();

// For whoever opens the console: the engine's own log, and where it is.
if (window.console) console.log('DeluQ: the source is at https://github.com/ericdahl-dev/DeluQ\n' +
  'On a board, the engine\'s log: ssh arduino@<board> journalctl -u deluq-engine -n 60');
