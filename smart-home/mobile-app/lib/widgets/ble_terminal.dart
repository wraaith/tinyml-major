import 'package:flutter/material.dart';
import 'package:flutter/services.dart';

import '../theme/app_theme.dart';
import '../services/ble_service.dart';

/// Collapsible BLE terminal log viewer with quick-command chips,
/// copy/clear actions, and smart auto-scroll.
class BleTerminal extends StatefulWidget {
  final List<LogEntry> logEntries;
  final VoidCallback onClear;
  final ValueChanged<String> onSend;
  final bool initiallyExpanded;

  const BleTerminal({
    super.key,
    required this.logEntries,
    required this.onClear,
    required this.onSend,
    this.initiallyExpanded = false,
  });

  @override
  State<BleTerminal> createState() => _BleTerminalState();
}

class _BleTerminalState extends State<BleTerminal> {
  final _controller = TextEditingController();
  final _scrollController = ScrollController();
  late bool _expanded;
  int _lastCount = 0;

  static const List<String> _quickCommands = [
    'STATUS',
    'HELP',
    'ON:1',
    'OFF:1',
    'TOGGLE:2',
  ];

  @override
  void initState() {
    super.initState();
    _expanded = widget.initiallyExpanded;
    _lastCount = widget.logEntries.length;
  }

  @override
  void didUpdateWidget(covariant BleTerminal oldWidget) {
    super.didUpdateWidget(oldWidget);
    // Only auto-scroll when new log lines actually arrive while expanded.
    if (widget.logEntries.length != _lastCount) {
      _lastCount = widget.logEntries.length;
      if (_expanded) {
        WidgetsBinding.instance.addPostFrameCallback((_) {
          if (_scrollController.hasClients) {
            _scrollController.animateTo(
              _scrollController.position.maxScrollExtent,
              duration: const Duration(milliseconds: 160),
              curve: Curves.easeOut,
            );
          }
        });
      }
    }
  }

  @override
  void dispose() {
    _controller.dispose();
    _scrollController.dispose();
    super.dispose();
  }

  void _handleSend() {
    final cmd = _controller.text.trim();
    if (cmd.isNotEmpty) {
      widget.onSend(cmd);
      _controller.clear();
    }
  }

  Future<void> _copyLogs() async {
    final text = widget.logEntries
        .map((e) => '[${e.formattedTime}] ${e.message}')
        .join('\n');
    await Clipboard.setData(ClipboardData(text: text));
    if (!mounted) return;
    ScaffoldMessenger.of(context).showSnackBar(
      SnackBar(
        content: const Text('BLE logs copied to clipboard'),
        backgroundColor: AppTheme.bgCardElevated,
        behavior: SnackBarBehavior.floating,
        duration: const Duration(seconds: 2),
      ),
    );
  }

  Color _logColor(LogType type) {
    switch (type) {
      case LogType.sent:
        return AppTheme.accentCyan;
      case LogType.received:
        return AppTheme.accentGreen;
      case LogType.error:
        return AppTheme.accentRed;
      case LogType.system:
        return AppTheme.textMuted;
    }
  }

  @override
  Widget build(BuildContext context) {
    return Container(
      decoration: BoxDecoration(
        color: AppTheme.bgCard,
        borderRadius: BorderRadius.circular(18),
        border: Border.all(color: AppTheme.borderGlass),
      ),
      child: Column(
        children: [
          // Collapsible Header
          InkWell(
            onTap: () {
              final next = !_expanded;
              setState(() => _expanded = next);
              if (next) {
                WidgetsBinding.instance.addPostFrameCallback((_) {
                  if (mounted) {
                    Scrollable.ensureVisible(
                      context,
                      duration: const Duration(milliseconds: 220),
                      curve: Curves.easeOutCubic,
                      alignment: 1.0,
                    );
                  }
                });
              }
            },
            borderRadius: BorderRadius.circular(18),
            child: Padding(
              padding: const EdgeInsets.symmetric(horizontal: 14, vertical: 12),
              child: Row(
                children: [
                  const Icon(Icons.terminal_rounded, size: 17, color: AppTheme.accentCyan),
                  const SizedBox(width: 8),
                  const Text(
                    'BLE CONSOLE',
                    style: TextStyle(
                      fontSize: 11.5,
                      fontWeight: FontWeight.w700,
                      letterSpacing: 1.0,
                      color: AppTheme.textSecondary,
                    ),
                  ),
                  const SizedBox(width: 8),
                  Container(
                    padding: const EdgeInsets.symmetric(horizontal: 7, vertical: 2),
                    decoration: BoxDecoration(
                      color: AppTheme.bgGlass,
                      borderRadius: BorderRadius.circular(100),
                      border: Border.all(color: AppTheme.borderGlass),
                    ),
                    child: Text(
                      '${widget.logEntries.length}',
                      style: const TextStyle(
                        fontSize: 10,
                        fontWeight: FontWeight.w600,
                        color: AppTheme.textMuted,
                      ),
                    ),
                  ),
                  const Spacer(),
                  if (_expanded) ...[
                    _miniIconAction(
                      icon: Icons.copy_rounded,
                      tooltip: 'Copy Logs',
                      onTap: _copyLogs,
                    ),
                    const SizedBox(width: 6),
                    _miniIconAction(
                      icon: Icons.delete_outline_rounded,
                      tooltip: 'Clear Logs',
                      onTap: widget.onClear,
                    ),
                    const SizedBox(width: 6),
                  ],
                  Icon(
                    _expanded ? Icons.expand_less_rounded : Icons.expand_more_rounded,
                    size: 20,
                    color: AppTheme.textMuted,
                  ),
                ],
              ),
            ),
          ),

          // Expandable Body
          if (_expanded)
            Padding(
              padding: const EdgeInsets.fromLTRB(12, 0, 12, 12),
              child: Column(
                crossAxisAlignment: CrossAxisAlignment.start,
                children: [
                  // Log viewer
                  Container(
                    height: 185,
                    width: double.infinity,
                    padding: const EdgeInsets.all(10),
                    decoration: BoxDecoration(
                      color: Colors.black.withValues(alpha: 0.35),
                      borderRadius: BorderRadius.circular(12),
                      border: Border.all(color: AppTheme.borderGlass),
                    ),
                    child: widget.logEntries.isEmpty
                        ? const Center(
                            child: Text(
                              'No BLE traffic yet',
                              style: TextStyle(
                                fontSize: 12,
                                color: AppTheme.textMuted,
                              ),
                            ),
                          )
                        : ListView.builder(
                            controller: _scrollController,
                            itemCount: widget.logEntries.length,
                            itemBuilder: (_, i) {
                              final entry = widget.logEntries[i];
                              return Padding(
                                padding: const EdgeInsets.symmetric(vertical: 1),
                                child: Text(
                                  '[${entry.formattedTime}] ${entry.message}',
                                  style: TextStyle(
                                    fontFamily: 'monospace',
                                    fontSize: 11,
                                    height: 1.55,
                                    color: _logColor(entry.type),
                                    fontStyle: entry.type == LogType.system
                                        ? FontStyle.italic
                                        : FontStyle.normal,
                                  ),
                                ),
                              );
                            },
                          ),
                  ),
                  const SizedBox(height: 10),

                  // Quick-command chips
                  SizedBox(
                    height: 28,
                    child: ListView.separated(
                      scrollDirection: Axis.horizontal,
                      itemCount: _quickCommands.length,
                      separatorBuilder: (_, __) => const SizedBox(width: 6),
                      itemBuilder: (_, i) {
                        final cmd = _quickCommands[i];
                        return ActionChip(
                          label: Text(
                            cmd,
                            style: const TextStyle(
                              fontFamily: 'monospace',
                              fontSize: 10.5,
                              fontWeight: FontWeight.w600,
                              color: AppTheme.accentCyan,
                            ),
                          ),
                          padding: const EdgeInsets.symmetric(horizontal: 6),
                          visualDensity: VisualDensity.compact,
                          backgroundColor: AppTheme.accentCyan.withValues(alpha: 0.08),
                          side: BorderSide(
                            color: AppTheme.accentCyan.withValues(alpha: 0.25),
                          ),
                          shape: RoundedRectangleBorder(
                            borderRadius: BorderRadius.circular(100),
                          ),
                          onPressed: () {
                            HapticFeedback.selectionClick();
                            widget.onSend(cmd);
                          },
                        );
                      },
                    ),
                  ),
                  const SizedBox(height: 10),

                  // Command input
                  Row(
                    children: [
                      Expanded(
                        child: TextField(
                          controller: _controller,
                          onSubmitted: (_) => _handleSend(),
                          style: const TextStyle(
                            fontFamily: 'monospace',
                            fontSize: 12.5,
                            color: AppTheme.textPrimary,
                          ),
                          decoration: InputDecoration(
                            hintText: 'e.g. ON:1, DIM:2,60, STATUS',
                            hintStyle: const TextStyle(
                              fontFamily: 'monospace',
                              fontSize: 11.5,
                              color: AppTheme.textMuted,
                            ),
                            contentPadding: const EdgeInsets.symmetric(
                              horizontal: 12,
                              vertical: 10,
                            ),
                            isDense: true,
                            filled: true,
                            fillColor: Colors.black.withValues(alpha: 0.22),
                            enabledBorder: OutlineInputBorder(
                              borderRadius: BorderRadius.circular(10),
                              borderSide: BorderSide(color: AppTheme.borderGlass),
                            ),
                            focusedBorder: OutlineInputBorder(
                              borderRadius: BorderRadius.circular(10),
                              borderSide: BorderSide(color: AppTheme.accentBlue),
                            ),
                          ),
                        ),
                      ),
                      const SizedBox(width: 8),
                      Container(
                        decoration: BoxDecoration(
                          borderRadius: BorderRadius.circular(10),
                          gradient: const LinearGradient(
                            colors: [AppTheme.accentBlue, AppTheme.accentCyan],
                          ),
                        ),
                        child: Material(
                          color: Colors.transparent,
                          child: InkWell(
                            onTap: _handleSend,
                            borderRadius: BorderRadius.circular(10),
                            child: const Padding(
                              padding: EdgeInsets.symmetric(
                                horizontal: 16,
                                vertical: 10,
                              ),
                              child: Text(
                                'Send',
                                style: TextStyle(
                                  fontSize: 12.5,
                                  fontWeight: FontWeight.w600,
                                  color: Colors.white,
                                ),
                              ),
                            ),
                          ),
                        ),
                      ),
                    ],
                  ),
                ],
              ),
            ),
        ],
      ),
    );
  }

  Widget _miniIconAction({
    required IconData icon,
    required String tooltip,
    required VoidCallback onTap,
  }) {
    return Tooltip(
      message: tooltip,
      child: InkWell(
        onTap: onTap,
        borderRadius: BorderRadius.circular(8),
        child: Padding(
          padding: const EdgeInsets.all(4),
          child: Icon(icon, size: 16, color: AppTheme.textMuted),
        ),
      ),
    );
  }
}
