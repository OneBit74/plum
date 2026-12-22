// SPDX-License-Identifier: MIT-0
// Logs the stack of uncaught errors (including WebAssembly traps) on one line, which
// browsers otherwise often report without one.
function engineLogUncaught(error) {
  const text = (error && error.stack) || String(error);
  console.log('uncaught: ' + text.split('\n').join(' | '));
}
addEventListener('error', (e) => engineLogUncaught(e.error || e.message));
addEventListener('unhandledrejection', (e) => engineLogUncaught(e.reason));
