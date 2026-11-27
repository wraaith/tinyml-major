import 'dart:math';
import 'package:flutter/material.dart';
import 'package:provider/provider.dart';

import '../theme/app_theme.dart';
import '../services/ble_service.dart';

/// BLE connection screen with animated dual-ring orb, capability pills,
/// cancellable scanning, and offline Demo Mode preview.
class ConnectionScreen extends StatefulWidget {
  const ConnectionScreen({super.key});

  @override
  State<ConnectionScreen> createState() => _ConnectionScreenState();
}

class _ConnectionScreenState extends State<ConnectionScreen>
    with TickerProviderStateMixin {
  late final AnimationController _orbCtrl;
  late final AnimationController _pulseCtrl;

  @override
  void initState() {
    super.initState();
    _orbCtrl = AnimationController(
      vsync: this,
      duration: const Duration(seconds: 20),
    )..repeat();
    _pulseCtrl = AnimationController(
      vsync: this,
      duration: const Duration(milliseconds: 1800),
    )..repeat(reverse: true);
  }

  @override
  void dispose() {
    _orbCtrl.dispose();
    _pulseCtrl.dispose();
    super.dispose();
  }

  @override
  Widget build(BuildContext context) {
    final ble = context.watch<BleService>();
    final hasError = ble.statusMessage.toLowerCase().contains('error') ||
        ble.statusMessage.toLowerCase().contains('failed') ||
        ble.statusMessage.toLowerCase().contains('not found');

    return Scaffold(
      body: Container(
        decoration: BoxDecoration(
          gradient: RadialGradient(
            center: const Alignment(0, -0.35),
            radius: 1.25,
            colors: [
              AppTheme.accentBlue.withValues(alpha: 0.12),
              AppTheme.accentPurple.withValues(alpha: 0.04),
              AppTheme.bgPrimary,
            ],
            stops: const [0.0, 0.45, 1.0],
          ),
        ),
        child: SafeArea(
          child: Center(
            child: SingleChildScrollView(
              padding: const EdgeInsets.symmetric(horizontal: 28, vertical: 24),
              child: ConstrainedBox(
                constraints: const BoxConstraints(maxWidth: 420),
                child: Column(
                  mainAxisAlignment: MainAxisAlignment.center,
                  children: [
                    // ── Animated Orb ─────────────────────────────────────
                    _buildOrb(ble.isScanning),
                    const SizedBox(height: 28),

                    // ── Title ────────────────────────────────────────────
                    RichText(
                      text: TextSpan(
                        style: Theme.of(context).textTheme.headlineMedium?.copyWith(
                              fontWeight: FontWeight.w800,
                              letterSpacing: -0.6,
                            ),
                        children: const [
                          TextSpan(text: 'SmartHome'),
                          TextSpan(
                            text: 'Ctrl',
                            style: TextStyle(color: AppTheme.accentCyan),
                          ),
                        ],
                      ),
                    ),
                    const SizedBox(height: 6),
                    Text(
                      'TinyML Voice & BLE Appliance Hub',
                      textAlign: TextAlign.center,
                      style: Theme.of(context).textTheme.bodyMedium?.copyWith(
                            color: AppTheme.textSecondary,
                          ),
                    ),
                    const SizedBox(height: 20),

                    // ── Capability Pills ─────────────────────────────────
                    Wrap(
                      spacing: 8,
                      runSpacing: 8,
                      alignment: WrapAlignment.center,
                      children: [
                        _capabilityPill(Icons.mic_rounded, 'Voice KWS', AppTheme.accentCyan),
                        _capabilityPill(Icons.tune_rounded, '4 Channels', AppTheme.accentAmber),
                        _capabilityPill(Icons.shield_outlined, 'Safety Guard', AppTheme.accentGreen),
                      ],
                    ),
                    const SizedBox(height: 36),

                    // ── Connect Button ───────────────────────────────────
                    _buildConnectButton(ble),
                    const SizedBox(height: 12),

                    // ── Cancel Scan OR Demo Preview ──────────────────────
                    AnimatedSwitcher(
                      duration: const Duration(milliseconds: 200),
                      child: ble.isScanning
                          ? TextButton.icon(
                              key: const ValueKey('cancel-scan'),
                              onPressed: () => ble.stopScan(),
                              icon: const Icon(Icons.close_rounded, size: 16),
                              label: const Text('Cancel Scan'),
                              style: TextButton.styleFrom(
                                foregroundColor: AppTheme.textSecondary,
                              ),
                            )
                          : TextButton.icon(
                              key: const ValueKey('demo-mode'),
                              onPressed: () => ble.enterDemoMode(),
                              icon: const Icon(Icons.play_circle_outline_rounded, size: 16),
                              label: const Text('Preview Dashboard (Demo Mode)'),
                              style: TextButton.styleFrom(
                                foregroundColor: AppTheme.accentCyan,
                              ),
                            ),
                    ),
                    const SizedBox(height: 8),

                    // ── Status message ───────────────────────────────────
                    AnimatedSwitcher(
                      duration: const Duration(milliseconds: 250),
                      child: Container(
                        key: ValueKey(ble.statusMessage),
                        padding: const EdgeInsets.symmetric(horizontal: 14, vertical: 8),
                        decoration: BoxDecoration(
                          color: hasError
                              ? AppTheme.accentRed.withValues(alpha: 0.08)
                              : AppTheme.bgGlass,
                          borderRadius: BorderRadius.circular(12),
                          border: Border.all(
                            color: hasError
                                ? AppTheme.accentRed.withValues(alpha: 0.25)
                                : AppTheme.borderGlass,
                          ),
                        ),
                        child: Text(
                          ble.statusMessage,
                          textAlign: TextAlign.center,
                          style: TextStyle(
                            fontSize: 12,
                            color: hasError ? AppTheme.accentRed : AppTheme.textSecondary,
                          ),
                        ),
                      ),
                    ),
                    const SizedBox(height: 36),

                    // ── BLE Badge ────────────────────────────────────────
                    Container(
                      padding: const EdgeInsets.symmetric(horizontal: 16, vertical: 8),
                      decoration: BoxDecoration(
                        borderRadius: BorderRadius.circular(100),
                        color: AppTheme.bgGlass,
                        border: Border.all(color: AppTheme.borderGlass),
                      ),
                      child: const Row(
                        mainAxisSize: MainAxisSize.min,
                        children: [
                          Icon(Icons.bluetooth_rounded, size: 14, color: AppTheme.textMuted),
                          SizedBox(width: 6),
                          Text(
                            'NORDIC UART • BLUETOOTH LE',
                            style: TextStyle(
                              fontSize: 10,
                              fontWeight: FontWeight.w600,
                              letterSpacing: 0.9,
                              color: AppTheme.textMuted,
                            ),
                          ),
                        ],
                      ),
                    ),
                  ],
                ),
              ),
            ),
          ),
        ),
      ),
    );
  }

  Widget _capabilityPill(IconData icon, String label, Color color) {
    return Container(
      padding: const EdgeInsets.symmetric(horizontal: 11, vertical: 6),
      decoration: BoxDecoration(
        color: color.withValues(alpha: 0.08),
        borderRadius: BorderRadius.circular(100),
        border: Border.all(color: color.withValues(alpha: 0.22)),
      ),
      child: Row(
        mainAxisSize: MainAxisSize.min,
        children: [
          Icon(icon, size: 13, color: color),
          const SizedBox(width: 5),
          Text(
            label,
            style: TextStyle(
              fontSize: 11,
              fontWeight: FontWeight.w600,
              color: AppTheme.textPrimary.withValues(alpha: 0.9),
            ),
          ),
        ],
      ),
    );
  }

  /// Animated concentric orb with rotating rings.
  Widget _buildOrb(bool isScanning) {
    return SizedBox(
      width: 176,
      height: 176,
      child: AnimatedBuilder(
        animation: Listenable.merge([_orbCtrl, _pulseCtrl]),
        builder: (context, _) {
          final pulse = (isScanning ? 0.94 : 0.90) + 0.10 * _pulseCtrl.value;
          return Stack(
            alignment: Alignment.center,
            children: [
              Transform.rotate(
                angle: _orbCtrl.value * 2 * pi,
                child: _ring(86, AppTheme.accentCyan.withValues(alpha: isScanning ? 0.20 : 0.09)),
              ),
              Transform.rotate(
                angle: -_orbCtrl.value * 2 * pi * 0.7,
                child: _ring(72, AppTheme.accentPurple.withValues(alpha: isScanning ? 0.24 : 0.12)),
              ),
              Transform.rotate(
                angle: _orbCtrl.value * 2 * pi * 0.5,
                child: _ring(58, AppTheme.accentBlue.withValues(alpha: isScanning ? 0.30 : 0.18)),
              ),
              Transform.scale(
                scale: pulse,
                child: Container(
                  width: 96,
                  height: 96,
                  decoration: BoxDecoration(
                    shape: BoxShape.circle,
                    gradient: RadialGradient(
                      center: const Alignment(-0.3, -0.3),
                      colors: [
                        AppTheme.accentCyan.withValues(alpha: isScanning ? 0.35 : 0.22),
                        AppTheme.accentBlue.withValues(alpha: 0.14),
                        AppTheme.bgSecondary,
                      ],
                    ),
                    boxShadow: [
                      BoxShadow(
                        color: AppTheme.accentCyan.withValues(alpha: isScanning ? 0.28 : 0.12),
                        blurRadius: 28,
                      ),
                    ],
                  ),
                  child: Icon(
                    isScanning ? Icons.bluetooth_searching_rounded : Icons.wifi_tethering_rounded,
                    size: 38,
                    color: AppTheme.accentCyan,
                  ),
                ),
              ),
            ],
          );
        },
      ),
    );
  }

  Widget _ring(double radius, Color color) {
    return Container(
      width: radius * 2,
      height: radius * 2,
      decoration: BoxDecoration(
        shape: BoxShape.circle,
        border: Border.all(color: color, width: 1.5),
      ),
    );
  }

  /// Gradient connect button with loading state.
  Widget _buildConnectButton(BleService ble) {
    return SizedBox(
      width: double.infinity,
      height: 56,
      child: DecoratedBox(
        decoration: BoxDecoration(
          borderRadius: BorderRadius.circular(100),
          gradient: const LinearGradient(
            colors: [AppTheme.accentBlue, AppTheme.accentCyan],
          ),
          boxShadow: [
            BoxShadow(
              color: AppTheme.accentBlue.withValues(alpha: 0.35),
              blurRadius: 24,
              offset: const Offset(0, 8),
            ),
          ],
        ),
        child: ElevatedButton(
          onPressed: ble.isScanning ? null : () => ble.scanAndConnect(),
          style: ElevatedButton.styleFrom(
            backgroundColor: Colors.transparent,
            disabledBackgroundColor: Colors.transparent,
            shadowColor: Colors.transparent,
            shape: RoundedRectangleBorder(
              borderRadius: BorderRadius.circular(100),
            ),
          ),
          child: ble.isScanning
              ? const Row(
                  mainAxisAlignment: MainAxisAlignment.center,
                  children: [
                    SizedBox(
                      width: 20,
                      height: 20,
                      child: CircularProgressIndicator(
                        strokeWidth: 2.5,
                        color: Colors.white,
                      ),
                    ),
                    SizedBox(width: 12),
                    Text(
                      'Scanning for SmartHomeCtrl…',
                      style: TextStyle(
                        fontSize: 15,
                        fontWeight: FontWeight.w600,
                        color: Colors.white,
                      ),
                    ),
                  ],
                )
              : const Row(
                  mainAxisAlignment: MainAxisAlignment.center,
                  children: [
                    Icon(Icons.bluetooth_connected_rounded, color: Colors.white, size: 20),
                    SizedBox(width: 10),
                    Text(
                      'Connect to Device',
                      style: TextStyle(
                        fontSize: 16,
                        fontWeight: FontWeight.w600,
                        color: Colors.white,
                      ),
                    ),
                  ],
                ),
        ),
      ),
    );
  }
}
