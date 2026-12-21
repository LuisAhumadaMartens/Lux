import CoreImage
import Foundation
import Metal
import MetalPerformanceShaders

let shaderSource = """
#include <metal_stdlib>
using namespace metal;

struct Varyings {
    float4 position [[position]];
    float2 uv;
};

struct Uniforms {
    float2 half_texel;
    float offset;
    float grade;
};

vertex Varyings vertex_main(uint id [[vertex_id]]) {
    float2 point = float2((id << 1) & 2, id & 2);
    Varyings out;
    out.position = float4(point * 2.0 - 1.0, 0.0, 1.0);
    out.uv = float2(point.x, 1.0 - point.y);
    return out;
}

fragment float4 down_main(Varyings in [[stage_in]], texture2d<float> source [[texture(0)]],
                          sampler linear [[sampler(0)]], constant Uniforms& uniforms [[buffer(0)]]) {
    float2 h = uniforms.half_texel * uniforms.offset;
    float4 sum = source.sample(linear, in.uv) * 4.0;
    sum += source.sample(linear, in.uv - h);
    sum += source.sample(linear, in.uv + h);
    sum += source.sample(linear, in.uv + float2(h.x, -h.y));
    sum += source.sample(linear, in.uv - float2(h.x, -h.y));
    return sum / 8.0;
}

fragment float4 up_main(Varyings in [[stage_in]], texture2d<float> source [[texture(0)]],
                        sampler linear [[sampler(0)]], constant Uniforms& uniforms [[buffer(0)]]) {
    float2 h = uniforms.half_texel * uniforms.offset;
    float4 sum = source.sample(linear, in.uv + float2(-h.x * 2.0, 0.0));
    sum += source.sample(linear, in.uv + float2(-h.x, h.y)) * 2.0;
    sum += source.sample(linear, in.uv + float2(0.0, h.y * 2.0));
    sum += source.sample(linear, in.uv + float2(h.x, h.y)) * 2.0;
    sum += source.sample(linear, in.uv + float2(h.x * 2.0, 0.0));
    sum += source.sample(linear, in.uv + float2(h.x, -h.y)) * 2.0;
    sum += source.sample(linear, in.uv + float2(0.0, -h.y * 2.0));
    sum += source.sample(linear, in.uv + float2(-h.x, -h.y)) * 2.0;
    float4 colour = sum / 12.0;
    if (uniforms.grade > 0.5) {
        float luma = dot(colour.rgb, float3(0.2126, 0.7152, 0.0722));
        colour.rgb = mix(float3(luma), colour.rgb, 1.4) * 0.6;
        float2 centred = in.uv - 0.5;
        colour.rgb *= 1.0 - 0.5 * dot(centred, centred);
    }
    return colour;
}
"""

struct Uniforms {
    var halfTexel: SIMD2<Float>
    var offset: Float
    var grade: Float
}

guard let device = MTLCreateSystemDefaultDevice(), let queue = device.makeCommandQueue() else {
    fatalError("Metal is unavailable")
}

func makeTexture(width: Int, height: Int, shared: Bool = false) -> MTLTexture {
    let descriptor = MTLTextureDescriptor.texture2DDescriptor(
        pixelFormat: .bgra8Unorm, width: width, height: height, mipmapped: false)
    descriptor.usage = [.shaderRead, .shaderWrite, .renderTarget]
    descriptor.storageMode = shared ? .shared : .private
    guard let texture = device.makeTexture(descriptor: descriptor) else {
        fatalError("Texture allocation failed")
    }
    return texture
}

func makeSource(width: Int, height: Int) -> MTLTexture {
    let texture = makeTexture(width: width, height: height, shared: true)
    var pixels = [UInt8](repeating: 255, count: width * height * 4)
    for y in 0..<height {
        for x in 0..<width {
            let index = (y * width + x) * 4
            pixels[index] = UInt8((x * 255) / width)
            pixels[index + 1] = UInt8((y * 255) / height)
            pixels[index + 2] = UInt8(((x / 96 + y / 96) % 2) * 200 + 40)
        }
    }
    texture.replace(
        region: MTLRegionMake2D(0, 0, width, height), mipmapLevel: 0, withBytes: pixels,
        bytesPerRow: width * 4)
    return texture
}

let library = try device.makeLibrary(source: shaderSource, options: nil)

func makePipeline(fragment: String) -> MTLRenderPipelineState {
    let descriptor = MTLRenderPipelineDescriptor()
    descriptor.vertexFunction = library.makeFunction(name: "vertex_main")
    descriptor.fragmentFunction = library.makeFunction(name: fragment)
    descriptor.colorAttachments[0].pixelFormat = .bgra8Unorm
    do {
        return try device.makeRenderPipelineState(descriptor: descriptor)
    } catch {
        fatalError("Pipeline creation failed: \(error)")
    }
}

let downPipeline = makePipeline(fragment: "down_main")
let upPipeline = makePipeline(fragment: "up_main")
let samplerDescriptor = MTLSamplerDescriptor()
samplerDescriptor.minFilter = .linear
samplerDescriptor.magFilter = .linear
samplerDescriptor.sAddressMode = .clampToEdge
samplerDescriptor.tAddressMode = .clampToEdge
guard let sampler = device.makeSamplerState(descriptor: samplerDescriptor) else {
    fatalError("Sampler creation failed")
}

func drawPass(
    commandBuffer: MTLCommandBuffer, pipeline: MTLRenderPipelineState, source: MTLTexture,
    destination: MTLTexture, grade: Bool
) {
    let pass = MTLRenderPassDescriptor()
    pass.colorAttachments[0].texture = destination
    pass.colorAttachments[0].loadAction = .dontCare
    pass.colorAttachments[0].storeAction = .store
    guard let encoder = commandBuffer.makeRenderCommandEncoder(descriptor: pass) else {
        fatalError("Encoder creation failed")
    }
    var uniforms = Uniforms(
        halfTexel: SIMD2<Float>(0.5 / Float(source.width), 0.5 / Float(source.height)), offset: 1.0,
        grade: grade ? 1.0 : 0.0)
    encoder.setRenderPipelineState(pipeline)
    encoder.setFragmentTexture(source, index: 0)
    encoder.setFragmentSamplerState(sampler, index: 0)
    encoder.setFragmentBytes(&uniforms, length: MemoryLayout<Uniforms>.stride, index: 0)
    encoder.drawPrimitives(type: .triangle, vertexStart: 0, vertexCount: 3)
    encoder.endEncoding()
}

struct Sample {
    var name: String
    var output: String
    var medianMs: Double
    var p95Ms: Double
}

func measure(name: String, output: MTLTexture, iterations: Int, encode: (MTLCommandBuffer) -> Void) -> Sample {
    var times: [Double] = []
    for iteration in 0..<(iterations + 20) {
        guard let commandBuffer = queue.makeCommandBuffer() else {
            fatalError("Command buffer creation failed")
        }
        encode(commandBuffer)
        commandBuffer.commit()
        commandBuffer.waitUntilCompleted()
        guard commandBuffer.status == .completed else {
            fatalError("GPU command failed: \(String(describing: commandBuffer.error))")
        }
        if iteration >= 20 {
            times.append((commandBuffer.gpuEndTime - commandBuffer.gpuStartTime) * 1000.0)
        }
    }
    times.sort()
    return Sample(
        name: name, output: "\(output.width)x\(output.height)", medianMs: times[times.count / 2],
        p95Ms: times[Int(Double(times.count) * 0.95)])
}

let source = makeSource(width: 1920, height: 1080)
let colourSpace = CGColorSpaceCreateDeviceRGB()
let coreImage = CIContext(mtlDevice: device)
var samples: [Sample] = []
let iterations = 300

for (width, height) in [(1920, 1080), (3840, 2160)] {
    let output = makeTexture(width: width, height: height)
    let scaled = makeTexture(width: width, height: height)
    let sigma = Float(width) / 48.0
    let scale = MPSImageBilinearScale(device: device)
    let fullBlur = MPSImageGaussianBlur(device: device, sigma: sigma)
    fullBlur.edgeMode = .clamp
    samples.append(
        measure(name: "gaussian_full_resolution", output: output, iterations: iterations) { commandBuffer in
            scale.encode(commandBuffer: commandBuffer, sourceTexture: source, destinationTexture: scaled)
            fullBlur.encode(commandBuffer: commandBuffer, sourceTexture: scaled, destinationTexture: output)
        })

    let small = makeTexture(width: 256, height: 144)
    let smallBlurred = makeTexture(width: 256, height: 144)
    let smallBlur = MPSImageGaussianBlur(device: device, sigma: sigma * 256.0 / Float(width))
    smallBlur.edgeMode = .clamp
    samples.append(
        measure(name: "scale_256_gaussian_scale", output: output, iterations: iterations) { commandBuffer in
            scale.encode(commandBuffer: commandBuffer, sourceTexture: source, destinationTexture: small)
            smallBlur.encode(commandBuffer: commandBuffer, sourceTexture: small, destinationTexture: smallBlurred)
            scale.encode(commandBuffer: commandBuffer, sourceTexture: smallBlurred, destinationTexture: output)
        })

    let levels = [(960, 540), (480, 270), (240, 135), (120, 68)].map { makeTexture(width: $0.0, height: $0.1) }
    samples.append(
        measure(name: "dual_filter_4_levels_graded", output: output, iterations: iterations) { commandBuffer in
            var previous = source
            for level in levels {
                drawPass(
                    commandBuffer: commandBuffer, pipeline: downPipeline, source: previous, destination: level,
                    grade: false)
                previous = level
            }
            for level in levels.dropLast().reversed() {
                drawPass(
                    commandBuffer: commandBuffer, pipeline: upPipeline, source: previous, destination: level,
                    grade: false)
                previous = level
            }
            drawPass(
                commandBuffer: commandBuffer, pipeline: upPipeline, source: previous, destination: output,
                grade: true)
        })

    guard let image = CIImage(mtlTexture: source, options: [.colorSpace: colourSpace]) else {
        fatalError("Core Image source creation failed")
    }
    let bounds = CGRect(x: 0, y: 0, width: width, height: height)
    let blurred = image
        .transformed(by: CGAffineTransform(scaleX: CGFloat(width) / 1920.0, y: CGFloat(height) / 1080.0))
        .clampedToExtent()
        .applyingGaussianBlur(sigma: Double(sigma))
        .cropped(to: bounds)
    samples.append(
        measure(name: "core_image_gaussian", output: output, iterations: iterations) { commandBuffer in
            coreImage.render(
                blurred, to: output, commandBuffer: commandBuffer, bounds: bounds, colorSpace: colourSpace)
        })
}

let report: [String: Any] = [
    "device": device.name,
    "source": "1920x1080 BGRA8",
    "iterations": iterations,
    "samples": samples.map {
        ["name": $0.name, "output": $0.output, "gpu_median_ms": $0.medianMs, "gpu_p95_ms": $0.p95Ms]
    },
]
let data = try JSONSerialization.data(withJSONObject: report, options: [.prettyPrinted, .sortedKeys])
FileHandle.standardOutput.write(data)
FileHandle.standardOutput.write(Data("\n".utf8))
