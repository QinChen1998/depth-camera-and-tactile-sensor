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
    # Standalone USB extension, not the capture DLL from the older archive.
    Usb = @{
        Package = 'Cxwl-Depth-Camera-SDK-v3.1.2-usb-1.0.0-windows-x64'
        Version = '1.0.0'
        Manifest = '080cd7089569a1ac36866511d77222dc630f0721d9984d504557151def51092f'
        Runtime = @('CxwlDepthUsb.dll', 'CxwlDepthUsbConfig.exe')
    }
    Decoders = @('avcodec-61.dll', 'avformat-61.dll', 'avutil-59.dll', 'swresample-5.dll', 'swscale-8.dll')
}
