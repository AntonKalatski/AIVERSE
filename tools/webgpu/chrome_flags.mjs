// Headless Chromium flags for the WebGPU browser tools (record_misses.mjs, smoke.mjs).
// Linux: ANGLE on Vulkan + no Graphite; with the default compositor, presenting a WebGPU canvas once breaks every
// later mapAsync ("valid external Instance reference no longer exists") on headless SwiftShader.
// Windows: ANGLE on Vulkan leaves requestAdapter() null, and Playwright's Chromium ships without dxil.dll, so Dawn's
// D3D12 backend must compile with FXC (use_dxc off) or requestDevice() fails.
// extra: comma-separated flags without the dashes (the tools' --chrome argument); later flags win.
export function chromeFlags(platform = process.platform, extra = '') {
    // Request the native Metal path explicitly. Vulkan flags select SwiftShader
    // even on Macs with a hardware adapter available.
    if (platform === 'darwin') return [
        '--headless=new', '--enable-gpu', '--enable-features=WebGPU', '--disable-features=Vulkan',
        '--use-gl=angle', '--use-angle=metal',
        ...(typeof extra === 'string' ? extra.split(',').filter(Boolean).map(f => '--' + f) : [])
    ];
    const angle = platform === 'win32' ? ['--use-angle=d3d11', '--disable-dawn-features=use_dxc'] : ['--use-angle=vulkan'];
    return ['--headless=new', '--enable-unsafe-webgpu', '--ignore-gpu-blocklist',
            '--enable-features=Vulkan,WebGPU', '--disable-features=SkiaGraphite', '--use-gl=angle', ...angle,
            ...(typeof extra === 'string' ? extra.split(',').filter(Boolean).map(f => '--' + f) : [])];
}
