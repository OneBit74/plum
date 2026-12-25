// SPDX-License-Identifier: MIT-0
// Fingers on the tutorial's page. Emscripten's GLFW makes a mouse of a finger, whose button is
// down while it touches: fine for a tap, but a swipe then drags and scrolls nothing. Here a
// swipe up or down turns the wheel; a tap clicks; a swipe sideways, or a finger held still for a
// moment first, drags as a mouse would (sliders, selecting text).
{
  const kWheelStep = 48;     // pixels a step scrolls (ScrollContainer::wheelStep)
  const kMoved = 8;          // pixels before a touch is a swipe
  const kHeldMs = 350;
  const kSlowdown = 0.95;    // of the speed, per 60th of a second, after a swipe

  const canvas = document.getElementById('canvas');
  canvas.style.touchAction = 'none';  // the browser neither scrolls nor zooms the page itself
  let touch = null;                   // the finger followed: {id, x, y (where it began), lastY, time, speed, mode, timer}
  let gliding = 0;                    // the animation frame of a swipe that goes on by itself

  const mouse = (type, x, y) =>
    canvas.dispatchEvent(new MouseEvent(type, { clientX: x, clientY: y, button: 0, buttons: type === 'mouseup' ? 0 : 1, bubbles: true, cancelable: true }));
  const wheel = (steps) =>
    canvas.dispatchEvent(new WheelEvent('wheel', { deltaY: steps * 100, bubbles: true, cancelable: true }));
  // Emscripten's GLFW makes a whole step of anything smaller, and a slow finger would scroll in
  // jumps. So a part of a step is sent as one step more and then one back: the engine adds up
  // what arrives between two frames.
  const scroll = (pixels) => {
    if (pixels === 0) return;
    const direction = Math.sign(pixels);
    wheel(pixels / kWheelStep + direction);
    wheel(-direction);
  };
  const drag = () => {
    touch.mode = 'drag';
    mouse('mousemove', touch.x, touch.y);
    mouse('mousedown', touch.x, touch.y);
  };
  const glide = (speed) => {  // pixels per millisecond
    let last = performance.now();
    const step = (now) => {
      scroll(speed * (now - last));
      speed *= kSlowdown ** ((now - last) / (1000 / 60));
      last = now;
      gliding = Math.abs(speed) > 0.05 ? requestAnimationFrame(step) : 0;
    };
    gliding = requestAnimationFrame(step);
  };

  // On the window, before the canvas (GLFW) gets them.
  const listen = (type, handle) => addEventListener(type, (event) => {
    if (event.target !== canvas) return;
    event.stopPropagation();
    event.preventDefault();  // no mouse events of the browser's own after it
    handle(event);
  }, { capture: true, passive: false });
  const followed = (event) => touch && [...event.changedTouches].find((t) => t.identifier === touch.id);

  listen('touchstart', (event) => {
    if (touch) return;  // a second finger
    cancelAnimationFrame(gliding);
    const { identifier: id, clientX: x, clientY: y } = event.changedTouches[0];
    touch = { id, x, y, lastY: y, time: event.timeStamp, speed: 0, mode: '' };
    touch.timer = setTimeout(drag, kHeldMs);
  });
  listen('touchmove', (event) => {
    const at = followed(event);
    if (!at) return;
    if (touch.mode === '') {
      const [dx, dy] = [Math.abs(at.clientX - touch.x), Math.abs(at.clientY - touch.y)];
      if (Math.max(dx, dy) < kMoved) return;
      clearTimeout(touch.timer);
      if (dx > dy) {
        drag();
      } else {
        touch.mode = 'scroll';
        mouse('mousemove', touch.x, touch.y);  // what is under the finger scrolls
      }
    }
    if (touch.mode === 'drag') {
      mouse('mousemove', at.clientX, at.clientY);
      return;
    }
    const moved = touch.lastY - at.clientY;
    const time = Math.max(event.timeStamp - touch.time, 1);
    touch.speed = 0.6 * (moved / time) + 0.4 * touch.speed;
    touch.lastY = at.clientY;
    touch.time = event.timeStamp;
    scroll(moved);
  });
  const end = (event) => {
    const at = followed(event);
    if (!at) return;
    const { mode, timer, x, y, speed, time } = touch;
    clearTimeout(timer);
    if (event.type === 'touchend' && mode === '') {
      mouse('mousemove', x, y);
      mouse('mousedown', x, y);
      mouse('mouseup', x, y);
    } else if (mode === 'drag') {
      mouse('mouseup', at.clientX, at.clientY);
    } else if (event.type === 'touchend' && mode === 'scroll' && event.timeStamp - time < 80) {
      glide(speed);  // the finger left while it moved
    }
    touch = null;
  };
  listen('touchend', end);
  listen('touchcancel', end);
}
