import Foundation
import Metal

let segments = 24
let stepsPerCurve = 8

func shape(radius: Float, wobble: Float, phase: Float) -> [Float] {
  var points: [(Float, Float)] = []
  for index in 0..<segments {
    let angle = Float(index) / Float(segments) * Float.pi * 2
    let distance = radius + wobble * sin(angle * 4 + phase)
    points.append((12 + distance * cos(angle), 12 + distance * sin(angle)))
  }
  var numbers: [Float] = [points[0].0, points[0].1]
  for index in 0..<segments {
    let from = points[index]
    let to = points[(index + 1) % segments]
    numbers.append(from.0 + (to.0 - from.0) / 3)
    numbers.append(from.1 + (to.1 - from.1) / 3)
    numbers.append(from.0 + (to.0 - from.0) * 2 / 3)
    numbers.append(from.1 + (to.1 - from.1) * 2 / 3)
    numbers.append(to.0)
    numbers.append(to.1)
  }
  return numbers
}

final class Raster {
  let size: Int
  let accumulation: UnsafeMutablePointer<Float>
  let mask: UnsafeMutablePointer<UInt8>

  init(size: Int) {
    self.size = size
    accumulation = UnsafeMutablePointer<Float>.allocate(capacity: size * size + size + 4)
    mask = UnsafeMutablePointer<UInt8>.allocate(capacity: size * size)
  }

  func clear() {
    accumulation.update(repeating: 0, count: size * size + size + 4)
  }

  func line(_ ax: Float, _ ay: Float, _ bx: Float, _ by: Float) {
    if ay == by {
      return
    }
    let direction: Float = ay < by ? 1 : -1
    let (x0, y0, x1, y1) = ay < by ? (ax, ay, bx, by) : (bx, by, ax, ay)
    let slope = (x1 - x0) / (y1 - y0)
    var x = x0
    let first = max(0, Int(y0))
    let last = min(size, Int(y1.rounded(.up)))
    if first >= last {
      return
    }
    for y in first..<last {
      let start = y * size
      let dy = min(Float(y + 1), y1) - max(Float(y), y0)
      let next = x + slope * dy
      let d = dy * direction
      let low = min(x, next)
      let high = max(x, next)
      let lowFloor = low.rounded(.down)
      let lowIndex = Int(lowFloor)
      let highCeil = high.rounded(.up)
      let highIndex = Int(highCeil)
      if highIndex <= lowIndex + 1 {
        let middle = 0.5 * (x + next) - lowFloor
        accumulation[start + lowIndex] += d - d * middle
        accumulation[start + lowIndex + 1] += d * middle
      } else {
        let s = 1 / (high - low)
        let lowFraction = low - lowFloor
        let a0 = 0.5 * s * (1 - lowFraction) * (1 - lowFraction)
        let highFraction = high - highCeil + 1
        let am = 0.5 * s * highFraction * highFraction
        accumulation[start + lowIndex] += d * a0
        if highIndex == lowIndex + 2 {
          accumulation[start + lowIndex + 1] += d * (1 - a0 - am)
        } else {
          let a1 = s * (1.5 - lowFraction)
          accumulation[start + lowIndex + 1] += d * (a1 - a0)
          if lowIndex + 2 < highIndex - 1 {
            for index in (lowIndex + 2)..<(highIndex - 1) {
              accumulation[start + index] += d * s
            }
          }
          let a2 = a1 + Float(highIndex - lowIndex - 3) * s
          accumulation[start + highIndex - 1] += d * (1 - a2 - am)
        }
        accumulation[start + highIndex] += d * am
      }
      x = next
    }
  }

  func resolve() {
    var sum: Float = 0
    for index in 0..<(size * size) {
      sum += accumulation[index]
      mask[index] = UInt8(min(abs(sum), 1) * 255)
    }
  }
}

func flatten(_ numbers: UnsafePointer<Float>, scale: Float, into points: UnsafeMutablePointer<Float>) -> Int {
  var count = 0
  var fromX = numbers[0] * scale
  var fromY = numbers[1] * scale
  points[0] = fromX
  points[1] = fromY
  count = 1
  for curve in 0..<segments {
    let base = 2 + curve * 6
    let c1x = numbers[base] * scale
    let c1y = numbers[base + 1] * scale
    let c2x = numbers[base + 2] * scale
    let c2y = numbers[base + 3] * scale
    let toX = numbers[base + 4] * scale
    let toY = numbers[base + 5] * scale
    for step in 1...stepsPerCurve {
      let t = Float(step) / Float(stepsPerCurve)
      let u = 1 - t
      let x = u * u * u * fromX + 3 * u * u * t * c1x + 3 * u * t * t * c2x + t * t * t * toX
      let y = u * u * u * fromY + 3 * u * u * t * c1y + 3 * u * t * t * c2y + t * t * t * toY
      points[count * 2] = x
      points[count * 2 + 1] = y
      count += 1
    }
    fromX = toX
    fromY = toY
  }
  return count
}

let first = shape(radius: 9, wobble: 0, phase: 0)
let second = shape(radius: 6, wobble: 3, phase: 1)
let blend = UnsafeMutablePointer<Float>.allocate(capacity: first.count)
let points = UnsafeMutablePointer<Float>.allocate(capacity: (segments * stepsPerCurve + 1) * 2)

func morph(_ amount: Float) {
  for index in 0..<first.count {
    blend[index] = first[index] + (second[index] - first[index]) * amount
  }
}

func fill(_ raster: Raster, amount: Float) {
  morph(amount)
  let count = flatten(blend, scale: Float(raster.size) / 24, into: points)
  raster.clear()
  for index in 0..<(count - 1) {
    raster.line(points[index * 2], points[index * 2 + 1], points[index * 2 + 2], points[index * 2 + 3])
  }
  raster.resolve()
}

func stroke(_ raster: Raster, amount: Float) {
  morph(amount)
  let scale = Float(raster.size) / 24
  let count = flatten(blend, scale: scale, into: points)
  let half = 0.75 * scale
  let drawn = max(1, Int(Float(count - 1) * (0.1 + 0.9 * amount)))
  raster.clear()
  for index in 0..<drawn {
    let ax = points[index * 2]
    let ay = points[index * 2 + 1]
    let bx = points[index * 2 + 2]
    let by = points[index * 2 + 3]
    let dx = bx - ax
    let dy = by - ay
    let length = max(0.0001, (dx * dx + dy * dy).squareRoot())
    let nx = -dy / length * half
    let ny = dx / length * half
    raster.line(ax + nx, ay + ny, bx + nx, by + ny)
    raster.line(bx + nx, by + ny, bx - nx, by - ny)
    raster.line(bx - nx, by - ny, ax - nx, ay - ny)
    raster.line(ax - nx, ay - ny, ax + nx, ay + ny)
  }
  raster.resolve()
}

func measure(_ iterations: Int, _ body: (Float) -> Void) -> (mean: Double, worst: Double) {
  var total: Double = 0
  var worst: Double = 0
  for iteration in 0..<iterations {
    let amount = Float(iteration % 120) / 119
    let start = DispatchTime.now().uptimeNanoseconds
    body(amount)
    let elapsed = Double(DispatchTime.now().uptimeNanoseconds - start) / 1000
    total += elapsed
    worst = max(worst, elapsed)
  }
  return (total / Double(iterations), worst)
}

let device = MTLCreateSystemDefaultDevice()
let descriptor = MTLTextureDescriptor.texture2DDescriptor(
  pixelFormat: .r8Unorm, width: 1024, height: 1024, mipmapped: false)
descriptor.usage = [.shaderRead]
let atlas = device?.makeTexture(descriptor: descriptor)
var checksum = 0

print("path: \(segments) cubic segments, \(segments * stepsPerCurve) flattened edges")
print("device: \(device?.name ?? "none")")
for size in [96, 192, 288] {
  let raster = Raster(size: size)
  for _ in 0..<200 {
    fill(raster, amount: 0.5)
  }
  let filled = measure(4000) { amount in
    fill(raster, amount: amount)
    checksum &+= Int(raster.mask[size * size / 2 + size / 2])
  }
  let stroked = measure(4000) { amount in
    stroke(raster, amount: amount)
    checksum &+= Int(raster.mask[size * size / 2 + size / 4])
  }
  var upload = (mean: 0.0, worst: 0.0)
  if let atlas {
    upload = measure(4000) { _ in
      atlas.replace(
        region: MTLRegionMake2D(0, 0, size, size), mipmapLevel: 0, withBytes: raster.mask, bytesPerRow: size)
    }
  }
  print(
    String(
      format:
        "%d px: morph and fill %.1f us (worst %.1f), morph and stroke draw %.1f us (worst %.1f), atlas upload %.1f us (worst %.1f)",
      size, filled.mean, filled.worst, stroked.mean, stroked.worst, upload.mean, upload.worst))
}
print("checksum: \(checksum)")
