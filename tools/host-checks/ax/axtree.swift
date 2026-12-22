// axtree <pid> <window title substring or "*"> <depth>: the accessibility tree
// of the matching windows, one element a line:
// role | title | description | value | x,y wxh
import ApplicationServices
import Foundation
let a = CommandLine.arguments
guard a.count >= 4 else { print("usage: axtree <pid> <window|*> <depth>"); exit(2) }
let app = AXUIElementCreateApplication(pid_t(Int32(a[1])!))
let want = a[2], maxDepth = Int(a[3])!
func attr(_ e: AXUIElement, _ n: String) -> CFTypeRef? { var v: CFTypeRef?; AXUIElementCopyAttributeValue(e, n as CFString, &v); return v }
func str(_ e: AXUIElement, _ n: String) -> String { if let v = attr(e, n) { return "\(v)" }; return "" }
func frame(_ e: AXUIElement) -> String {
  var p = CGPoint.zero, s = CGSize.zero
  if let v = attr(e, kAXPositionAttribute) { if CFGetTypeID(v) == AXValueGetTypeID() { AXValueGetValue(v as! AXValue, .cgPoint, &p) } }
  if let v = attr(e, kAXSizeAttribute) { if CFGetTypeID(v) == AXValueGetTypeID() { AXValueGetValue(v as! AXValue, .cgSize, &s) } }
  return "\(Int(p.x)),\(Int(p.y)) \(Int(s.width))x\(Int(s.height))"
}
func walk(_ e: AXUIElement, _ d: Int) {
  print(String(repeating: "  ", count: d) + [str(e, kAXRoleAttribute), str(e, kAXTitleAttribute), str(e, kAXDescriptionAttribute), String(str(e, kAXValueAttribute).prefix(60)), frame(e)].joined(separator: " | "))
  if d >= maxDepth { return }
  if let kids = attr(e, kAXChildrenAttribute) as? [AXUIElement] { for k in kids { walk(k, d + 1) } }
}
if let wins = attr(app, kAXWindowsAttribute) as? [AXUIElement] {
  for w in wins where want == "*" || str(w, kAXTitleAttribute).contains(want) { walk(w, 0) }
}
