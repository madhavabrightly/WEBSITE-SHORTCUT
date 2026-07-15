Website Shortcut Watcher
========================

Best language for this app: C++ for active monitoring, C# for a polished tray app.

Why this is now C++:
- It monitors the active browser window through Windows UI Automation.
- It also scans Opera GX history directly, because Opera GX does not always expose its address bar URL reliably.
- It creates shortcuts immediately when a browser URL is visible in the address bar.
- It does not depend on browser history databases being updated or unlocked.

How to use:
1. Open this folder:
   C:\Users\brigh\Desktop\trying_new\website_shortcut_watcher

2. Double-click:
   Run watcher hidden.bat

3. Shortcuts will appear in:
   C:\Users\brigh\Desktop\trying_new\website_shortcut_watcher\website_shortcuts

4. To test it with a visible window, double-click:
   Run watcher visible.bat

5. To scan once and stop, double-click:
   Scan once.bat

6. To make it start automatically with Windows, double-click:
   Install startup.bat

7. To stop the hidden watcher, double-click:
   Stop watcher.bat

Notes:
- It sees browser URLs only while the browser window is active and Windows lets UI Automation read the address bar.
- Opera GX is also tracked from:
  C:\Users\brigh\AppData\Roaming\Opera Software\Opera GX Stable\Default\History
- It creates one shortcut per unique URL.
- Supported browsers: Chrome, Edge, Brave, Firefox, Vivaldi, Opera.
- If the exe is missing, run "Build C++ watcher.bat".
