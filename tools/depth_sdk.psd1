@{
    Package = 'CXWL-Depth-SDK-3.4.0'
    Version = '3.4.0'
    Abi = 3
    Exports = 59
    # 3.4.0 Base and IMU share the C ABI, import library and runtime.
    # Only the actual device can determine supported profiles and modes.
    Manifests = @{
        Base = '959c53170f7adb36564649b302fc6c520867a3cc4afb51ed3d95c28be679bcfb'
        IMU = '0e4c8d7336abb5383124059659c79611c7efe6938e80bb9a493764c565ebfb1d'
    }
    Decoders = @('avcodec-61.dll', 'avformat-61.dll', 'avutil-59.dll', 'swresample-5.dll', 'swscale-8.dll')
}
