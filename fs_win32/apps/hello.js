/*
 * hello.js - loaded by the system through the filesystem.
 *
 * This file lives on the simulated device volume (fs_win32/apps/).  Run it:
 *
 *   wsnOS.exe js apps/hello.js
 *
 * Drop any other .js file here and select it the same way:
 *
 *   wsnOS.exe js my_app.js
 */

console.log('hello from ' + os.engine() + ' on wsnOS');
console.log('loaded through the device filesystem');

for (var i = 1; i <= 3; i++) {
  console.log('step ' + i + '  uptime=' + os.uptime() + ' ms');
  os.sleep(300);
}

console.log('hello.js done');
