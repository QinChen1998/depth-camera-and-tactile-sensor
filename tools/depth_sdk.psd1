@{
    # Windows-x64 from the 2026-12-16 Viewer / Host 1.2.0 bundle.
    Package = 'Cxwl-Depth-Camera-SDK-v3.1.2-usb-1.0.0-windows-x64'
    Version = '3.1.2'
    Abi = 3
    Usb = '1.0.0'
    ManifestSha256 = '080cd7089569a1ac36866511d77222dc630f0721d9984d504557151def51092f'
    Runtime = @('CxwlDepthSdk.dll', 'CxwlDepthUsb.dll', 'CxwlDepthUsbConfig.exe')
    Decoders = @('avcodec-61.dll', 'avformat-61.dll', 'avutil-59.dll', 'swresample-5.dll', 'swscale-8.dll')
}
