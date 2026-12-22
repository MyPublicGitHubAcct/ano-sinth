// keypid <pid> <keycode>: posts one key press to that process only.
import CoreGraphics
import Foundation
let a = CommandLine.arguments
guard a.count >= 3 else { print("usage: keypid <pid> <keycode>"); exit(2) }
let pid = pid_t(Int32(a[1])!)
let code = CGKeyCode(UInt16(a[2])!)
let src = CGEventSource(stateID: .hidSystemState)
for down in [true, false] {
  if let e = CGEvent(keyboardEventSource: src, virtualKey: code, keyDown: down) { e.postToPid(pid) }
  usleep(20000)
}
