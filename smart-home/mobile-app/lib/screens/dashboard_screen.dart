import 'package:flutter/material.dart';
import 'package:flutter/services.dart';
import 'package:provider/provider.dart';

import '../theme/app_theme.dart';
import '../services/ble_service.dart';
import '../models/appliance.dart';
import '../widgets/appliance_card.dart';
import '../widgets/scene_button.dart';
import '../widgets/emergency_button.dart';
import '../widgets/ble_terminal.dart';

/// Main dashboard screen showing live telemetry summary, safety alerts,
/// appliance controls, scenes, confirmed emergency stop, and collapsible BLE log.
class DashboardScreen extends StatefulWidget {
  const DashboardScreen({super.key});

  @override
  State<DashboardScreen> createState() => _DashboardScreenState();
}

class _DashboardScreenState extends State<DashboardScreen> {
  String? _queuedError;

  @override
  void didChangeDependencies() {
    super.didChangeDependencies();
    final ble = context.watch<BleService>();
    final err = ble.lastError;
    if (err != null && err != _queuedError) {
      _queuedError = err;
      WidgetsBinding.instance.addPostFrameCallback((_) {
        if (!mounted) return;
        _queuedError = null;
        _showErrorSnackbar(err);
        context.read<BleService>().clearError();
      });
    }
  }

  void _showErrorSnackbar(String message) {
    if (!mounted) return;
    HapticFeedback.heavyImpact();
    ScaffoldMessenger.of(context).showSnackBar(
      SnackBar(
        content: Row(
          children: [
            const Icon(Icons.error_outline, color: Colors.white, size: 18),
            const SizedBox(width: 10),
            Expanded(
              child: Text(
                message,
                style: const TextStyle(
                  fontWeight: FontWeight.w500,
                  fontSize: 13,
                ),
              ),
            ),
          ],
        ),
        backgroundColor: AppTheme.accentRed.withValues(alpha: 0.92),
        behavior: SnackBarBehavior.floating,
        shape: RoundedRectangleBorder(borderRadius: BorderRadius.circular(12)),
        margin: const EdgeInsets.fromLTRB(16, 0, 16, 16),
        duration: const Duration(seconds: 3),
      ),
    );
  }

  Future<void> _confirmEmergencyStop(BleService ble) async {
    final confirmed = await showDialog<bool>(
      context: context,
      builder: (ctx) => AlertDialog(
        title: const Row(
          children: [
            Icon(Icons.warning_amber_rounded, color: AppTheme.accentRed),
            SizedBox(width: 10),
            Text(
              'Trigger Emergency Stop?',
              style: TextStyle(fontSize: 17, fontWeight: FontWeight.w700),
            ),
          ],
        ),
        content: const Text(
          'All 4 appliances will immediately shut off and enter safety lock on the controller.',
          style: TextStyle(fontSize: 13.5, color: AppTheme.textSecondary),
        ),
        actions: [
          TextButton(
            onPressed: () => Navigator.of(ctx).pop(false),
            child: const Text('Cancel'),
          ),
          FilledButton(
            style: FilledButton.styleFrom(
              backgroundColor: AppTheme.accentRed,
              foregroundColor: Colors.white,
            ),
            onPressed: () => Navigator.of(ctx).pop(true),
            child: const Text('Shut Off All'),
          ),
        ],
      ),
    );

    if (confirmed == true) {
      HapticFeedback.heavyImpact();
      await ble.emergencyStop();
    }
  }

  String _formatSyncLabel(BleService ble) {
    if (ble.isDemoMode) return 'Demo Preview • Simulated';
    if (!ble.isConnected) return 'Disconnected';
    final t = ble.lastSyncTime;
    if (t == null) return 'Connected • Listening';
    final h = t.hour.toString().padLeft(2, '0');
    final m = t.minute.toString().padLeft(2, '0');
    final s = t.second.toString().padLeft(2, '0');
    return 'Connected • Synced $h:$m:$s';
  }

  @override
  Widget build(BuildContext context) {
    final ble = context.watch<BleService>();

    return Scaffold(
      body: Container(
        decoration: BoxDecoration(
          gradient: RadialGradient(
            center: const Alignment(-0.5, -0.85),
            radius: 1.5,
            colors: [
              AppTheme.accentBlue.withValues(alpha: 0.08),
              AppTheme.accentPurple.withValues(alpha: 0.03),
              AppTheme.bgPrimary,
            ],
            stops: const [0.0, 0.4, 1.0],
          ),
        ),
        child: SafeArea(
          child: Center(
            child: ConstrainedBox(
              constraints: const BoxConstraints(maxWidth: 560),
              child: Column(
                children: [
                  // ── Top Bar ─────────────────────────────────────────────
                  _buildTopBar(context, ble),

                  // ── Reconnecting banner ────────────────────────────────
                  if (ble.isReconnecting) _buildReconnectBanner(),

                  // ── Safety / Emergency alert banner ────────────────────
                  if (ble.safetyAlert != null) _buildSafetyBanner(ble),

                  // ── Scrollable Content with Pull-to-Refresh ────────────
                  Expanded(
                    child: RefreshIndicator(
                      onRefresh: () => ble.refreshStatus(),
                      color: AppTheme.accentCyan,
                      backgroundColor: AppTheme.bgCardElevated,
                      child: ListView(
                        physics: const AlwaysScrollableScrollPhysics(),
                        padding: const EdgeInsets.fromLTRB(16, 14, 16, 28),
                        children: [
                          // System Overview card
                          _buildOverviewCard(ble),
                          const SizedBox(height: 18),

                          // Appliance grid (2x2)
                          _sectionTitle('Appliances'),
                          const SizedBox(height: 10),
                          _buildApplianceGrid(ble),
                          const SizedBox(height: 20),

                          // Scenes
                          _sectionTitle('Quick Scenes'),
                          const SizedBox(height: 10),
                          _buildSceneRow(ble),
                          const SizedBox(height: 18),

                          // Emergency Stop (confirmed)
                          EmergencyButton(
                            onPressed: () => _confirmEmergencyStop(ble),
                          ),
                          const SizedBox(height: 18),

                          // Collapsible Terminal
                          BleTerminal(
                            logEntries: ble.logEntries,
                            onClear: () => ble.clearLog(),
                            onSend: (cmd) => ble.sendCommand(cmd),
                          ),
                        ],
                      ),
                    ),
                  ),
                ],
              ),
            ),
          ),
        ),
      ),
    );
  }

  // ═══════════════════════════════════════════════════════════════════════
  // TOP BAR & BANNERS
  // ═══════════════════════════════════════════════════════════════════════

  Widget _buildTopBar(BuildContext context, BleService ble) {
    return Container(
      padding: const EdgeInsets.symmetric(horizontal: 16, vertical: 10),
      decoration: BoxDecoration(
        color: AppTheme.bgPrimary.withValues(alpha: 0.85),
        border: Border(
          bottom: BorderSide(color: AppTheme.borderGlass),
        ),
      ),
      child: Row(
        children: [
          _AnimatedDot(isConnected: ble.isConnected, isDemo: ble.isDemoMode),
          const SizedBox(width: 10),
          Expanded(
            child: Column(
              crossAxisAlignment: CrossAxisAlignment.start,
              children: [
                Row(
                  children: [
                    Flexible(
                      child: Text(
                        ble.deviceName,
                        overflow: TextOverflow.ellipsis,
                        style: const TextStyle(
                          fontSize: 15,
                          fontWeight: FontWeight.w700,
                          color: AppTheme.textPrimary,
                        ),
                      ),
                    ),
                    if (ble.isDemoMode) ...[
                      const SizedBox(width: 8),
                      Container(
                        padding: const EdgeInsets.symmetric(horizontal: 7, vertical: 2),
                        decoration: BoxDecoration(
                          color: AppTheme.accentCyan.withValues(alpha: 0.15),
                          borderRadius: BorderRadius.circular(100),
                          border: Border.all(
                            color: AppTheme.accentCyan.withValues(alpha: 0.35),
                          ),
                        ),
                        child: const Text(
                          'DEMO',
                          style: TextStyle(
                            fontSize: 9,
                            fontWeight: FontWeight.w800,
                            letterSpacing: 0.8,
                            color: AppTheme.accentCyan,
                          ),
                        ),
                      ),
                    ],
                  ],
                ),
                Text(
                  _formatSyncLabel(ble),
                  style: TextStyle(
                    fontSize: 10.5,
                    fontWeight: FontWeight.w500,
                    color: ble.isDemoMode
                        ? AppTheme.accentCyan
                        : (ble.isConnected
                            ? AppTheme.accentGreen
                            : AppTheme.textMuted),
                  ),
                ),
              ],
            ),
          ),
          _topBarButton(
            icon: Icons.refresh_rounded,
            tooltip: 'Refresh Status',
            onPressed: () {
              HapticFeedback.lightImpact();
              ble.refreshStatus();
            },
          ),
          const SizedBox(width: 8),
          _topBarButton(
            icon: Icons.power_settings_new_rounded,
            tooltip: ble.isDemoMode ? 'Exit Demo' : 'Disconnect',
            onPressed: () {
              HapticFeedback.mediumImpact();
              ble.disconnect();
            },
            danger: true,
          ),
        ],
      ),
    );
  }

  Widget _buildReconnectBanner() {
    return Container(
      width: double.infinity,
      padding: const EdgeInsets.symmetric(horizontal: 16, vertical: 10),
      decoration: BoxDecoration(
        gradient: LinearGradient(
          colors: [
            AppTheme.accentAmber.withValues(alpha: 0.16),
            AppTheme.accentAmber.withValues(alpha: 0.05),
          ],
        ),
        border: Border(
          bottom: BorderSide(color: AppTheme.accentAmber.withValues(alpha: 0.3)),
        ),
      ),
      child: const Row(
        children: [
          SizedBox(
            width: 14,
            height: 14,
            child: CircularProgressIndicator(
              strokeWidth: 2,
              color: AppTheme.accentAmber,
            ),
          ),
          SizedBox(width: 10),
          Text(
            'Connection lost — reconnecting…',
            style: TextStyle(
              fontSize: 12,
              fontWeight: FontWeight.w600,
              color: AppTheme.accentAmber,
            ),
          ),
        ],
      ),
    );
  }

  Widget _buildSafetyBanner(BleService ble) {
    final isEmergency = ble.emergencyActive;
    final color = isEmergency ? AppTheme.accentRed : AppTheme.accentAmber;

    return Container(
      width: double.infinity,
      padding: const EdgeInsets.symmetric(horizontal: 16, vertical: 10),
      decoration: BoxDecoration(
        color: color.withValues(alpha: 0.14),
        border: Border(
          bottom: BorderSide(color: color.withValues(alpha: 0.35)),
        ),
      ),
      child: Row(
        children: [
          Icon(Icons.shield_outlined, size: 17, color: color),
          const SizedBox(width: 10),
          Expanded(
            child: Text(
              ble.safetyAlert!,
              style: TextStyle(
                fontSize: 12,
                fontWeight: FontWeight.w600,
                color: color,
              ),
            ),
          ),
          if (isEmergency) ...[
            TextButton(
              onPressed: () => ble.clearEmergency(),
              style: TextButton.styleFrom(
                foregroundColor: color,
                padding: const EdgeInsets.symmetric(horizontal: 10, vertical: 4),
                minimumSize: Size.zero,
                tapTargetSize: MaterialTapTargetSize.shrinkWrap,
              ),
              child: const Text(
                'Reset',
                style: TextStyle(fontSize: 12, fontWeight: FontWeight.w700),
              ),
            ),
            const SizedBox(width: 4),
          ],
          IconButton(
            onPressed: () => ble.dismissSafetyAlert(),
            icon: Icon(Icons.close_rounded, size: 16, color: color),
            visualDensity: VisualDensity.compact,
            padding: EdgeInsets.zero,
            constraints: const BoxConstraints(),
          ),
        ],
      ),
    );
  }

  Widget _topBarButton({
    required IconData icon,
    required String tooltip,
    required VoidCallback onPressed,
    bool danger = false,
  }) {
    return Tooltip(
      message: tooltip,
      child: Material(
        color: AppTheme.bgGlass,
        borderRadius: BorderRadius.circular(10),
        child: InkWell(
          onTap: onPressed,
          borderRadius: BorderRadius.circular(10),
          child: Container(
            width: 40,
            height: 40,
            decoration: BoxDecoration(
              borderRadius: BorderRadius.circular(10),
              border: Border.all(color: AppTheme.borderGlass),
            ),
            child: Icon(
              icon,
              size: 19,
              color: danger ? AppTheme.accentRed : AppTheme.textSecondary,
            ),
          ),
        ),
      ),
    );
  }

  // ═══════════════════════════════════════════════════════════════════════
  // SYSTEM OVERVIEW CARD
  // ═══════════════════════════════════════════════════════════════════════

  Widget _buildOverviewCard(BleService ble) {
    final active = ble.activeCount;
    final ma = ble.estimatedCurrentMa;
    final maxMa = ble.effectiveMaxCurrentMa;
    final ratio = (ma / maxMa).clamp(0.0, 1.0);
    final meterColor = AppTheme.loadColor(ratio);
    final loadPrefix = ble.loadSource == 'SENSOR' ? 'Load' : 'Est. Load';

    return Container(
      padding: const EdgeInsets.all(14),
      decoration: BoxDecoration(
        gradient: LinearGradient(
          begin: Alignment.topLeft,
          end: Alignment.bottomRight,
          colors: [
            AppTheme.bgCardElevated,
            AppTheme.bgCard,
          ],
        ),
        borderRadius: BorderRadius.circular(18),
        border: Border.all(color: AppTheme.borderGlass),
      ),
      child: Column(
        children: [
          Row(
            children: [
              Container(
                width: 36,
                height: 36,
                decoration: BoxDecoration(
                  color: AppTheme.accentBlue.withValues(alpha: 0.14),
                  borderRadius: BorderRadius.circular(10),
                ),
                child: const Icon(
                  Icons.bolt_rounded,
                  size: 20,
                  color: AppTheme.accentCyan,
                ),
              ),
              const SizedBox(width: 12),
              Expanded(
                child: Column(
                  crossAxisAlignment: CrossAxisAlignment.start,
                  children: [
                    Text(
                      '$active of ${ble.appliances.length} Active',
                      style: const TextStyle(
                        fontSize: 14,
                        fontWeight: FontWeight.w700,
                        color: AppTheme.textPrimary,
                      ),
                    ),
                    Text(
                      '$loadPrefix: $ma / $maxMa mA',
                      style: const TextStyle(
                        fontSize: 11.5,
                        color: AppTheme.textSecondary,
                      ),
                    ),
                  ],
                ),
              ),
              if (active > 0)
                TextButton.icon(
                  onPressed: () {
                    HapticFeedback.selectionClick();
                    ble.activateScene(Scene.presets[0]);
                  },
                  icon: const Icon(Icons.power_off_rounded, size: 15),
                  label: const Text('All Off'),
                  style: TextButton.styleFrom(
                    foregroundColor: AppTheme.textPrimary,
                    backgroundColor: AppTheme.bgGlass,
                    padding: const EdgeInsets.symmetric(horizontal: 12, vertical: 6),
                    shape: RoundedRectangleBorder(
                      borderRadius: BorderRadius.circular(100),
                      side: BorderSide(color: AppTheme.borderGlass),
                    ),
                    textStyle: const TextStyle(
                      fontSize: 11.5,
                      fontWeight: FontWeight.w600,
                    ),
                  ),
                ),
            ],
          ),
          const SizedBox(height: 12),
          ClipRRect(
            borderRadius: BorderRadius.circular(100),
            child: TweenAnimationBuilder<double>(
              tween: Tween(begin: 0.0, end: ratio),
              duration: const Duration(milliseconds: 350),
              curve: Curves.easeOutCubic,
              builder: (_, value, __) => LinearProgressIndicator(
                value: value,
                minHeight: 6,
                backgroundColor: AppTheme.borderGlass,
                valueColor: AlwaysStoppedAnimation<Color>(meterColor),
              ),
            ),
          ),
        ],
      ),
    );
  }

  // ═══════════════════════════════════════════════════════════════════════
  // APPLIANCE GRID & SCENES
  // ═══════════════════════════════════════════════════════════════════════

  Widget _buildApplianceGrid(BleService ble) {
    return GridView.builder(
      shrinkWrap: true,
      physics: const NeverScrollableScrollPhysics(),
      itemCount: ble.appliances.length,
      gridDelegate: const SliverGridDelegateWithFixedCrossAxisCount(
        crossAxisCount: 2,
        mainAxisSpacing: 12,
        crossAxisSpacing: 12,
        mainAxisExtent: 196,
      ),
      itemBuilder: (_, index) {
        final app = ble.appliances[index];
        return ApplianceCard(
          appliance: app,
          accentColor: AppTheme.applianceColor(app.id),
          onToggle: () {
            HapticFeedback.mediumImpact();
            ble.toggleAppliance(app.id);
          },
          onIntensityChanged: (val) => ble.setIntensity(app.id, val),
        );
      },
    );
  }

  Widget _buildSceneRow(BleService ble) {
    return Row(
      children: Scene.presets
          .map(
            (scene) => Expanded(
              child: Padding(
                padding: EdgeInsets.only(
                  left: scene.id == 1 ? 0 : 4,
                  right: scene.id == Scene.presets.length ? 0 : 4,
                ),
                child: SceneButton(
                  scene: scene,
                  isActive: ble.activeScene == scene.id,
                  onPressed: () {
                    HapticFeedback.selectionClick();
                    ble.activateScene(scene);
                  },
                ),
              ),
            ),
          )
          .toList(),
    );
  }

  Widget _sectionTitle(String text) {
    return Text(
      text.toUpperCase(),
      style: const TextStyle(
        fontSize: 11,
        fontWeight: FontWeight.w700,
        letterSpacing: 1.2,
        color: AppTheme.textMuted,
      ),
    );
  }
}

/// Animated connection dot with pulsing glow effect.
class _AnimatedDot extends StatefulWidget {
  final bool isConnected;
  final bool isDemo;
  const _AnimatedDot({required this.isConnected, this.isDemo = false});

  @override
  State<_AnimatedDot> createState() => _AnimatedDotState();
}

class _AnimatedDotState extends State<_AnimatedDot>
    with SingleTickerProviderStateMixin {
  late final AnimationController _ctrl;

  @override
  void initState() {
    super.initState();
    _ctrl = AnimationController(
      vsync: this,
      duration: const Duration(milliseconds: 1500),
    )..repeat(reverse: true);
  }

  @override
  void dispose() {
    _ctrl.dispose();
    super.dispose();
  }

  @override
  Widget build(BuildContext context) {
    final dotColor = widget.isDemo
        ? AppTheme.accentCyan
        : (widget.isConnected ? AppTheme.accentGreen : AppTheme.accentRed);

    return AnimatedBuilder(
      animation: _ctrl,
      builder: (context, _) {
        final glowRadius = widget.isConnected ? 4.0 + 6.0 * _ctrl.value : 0.0;
        return Container(
          width: 10,
          height: 10,
          decoration: BoxDecoration(
            shape: BoxShape.circle,
            color: dotColor,
            boxShadow: widget.isConnected
                ? [
                    BoxShadow(
                      color: dotColor.withValues(alpha: 0.55),
                      blurRadius: glowRadius,
                    ),
                  ]
                : null,
          ),
        );
      },
    );
  }
}
