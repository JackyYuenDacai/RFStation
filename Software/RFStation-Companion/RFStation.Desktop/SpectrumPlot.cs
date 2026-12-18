using System;
using System.Collections.Generic;
using System.Globalization;
using Avalonia;
using Avalonia.Controls;
using Avalonia.Input;
using Avalonia.Media;
using RFStation.Core;

namespace RFStation.Desktop;

/// <summary>One most recent RSSI reading and one held peak per radio channel.</summary>
public sealed class SpectrumPlot : Control
{
    private const int Missing = short.MinValue;
    private static readonly Brush Card = Solid(0x111C2B);
    private static readonly Brush Muted = Solid(0x9AAFC6);
    private static readonly Brush Bright = Solid(0xE6EFF9);
    private static readonly Brush Signal = Solid(0x40D6CB);
    private static readonly Brush Peak = Solid(0xFFB457);
    private static readonly Brush Popup = Solid(0x0A1320);
    private static readonly Brush SignalFill = new LinearGradientBrush
    {
        StartPoint = new RelativePoint(0, 0, RelativeUnit.Relative),
        EndPoint = new RelativePoint(0, 1, RelativeUnit.Relative),
        GradientStops = new GradientStops
        {
            new GradientStop(Color.FromArgb(94, 64, 214, 203), 0),
            new GradientStop(Color.FromArgb(5, 64, 214, 203), 1)
        }
    };
    private static readonly Pen Grid = Stroke(Solid(0x28384A), 1);
    private static readonly Pen Outline = Stroke(Solid(0x415770), 1);
    private static readonly Pen Trace = Stroke(Signal, 2);
    private static readonly Pen Held = Stroke(Peak, 1.3);
    private static readonly Pen CursorLine = Stroke(Muted, 1, new DashStyle(new double[] { 4, 4 }, 0));
    private static readonly Pen SelectedLine = Stroke(Signal, 1);
    private static readonly Typeface LabelFont = new(FontFamily.Default);
    private readonly int[] _live = new int[64];
    private readonly int[] _peaks = new int[64];
    private int _first, _last;
    public FrequencyPlan Plan { get; private set; }
    private int? _hover, _selected;
    private bool _showPeak = true;
    private Rect _plot;
    private readonly Dictionary<string, FormattedText> _axisLabels = new();

    public SpectrumPlot()
    {
        Focusable = true;
        ClipToBounds = true;
        Cursor = new Cursor(StandardCursorType.Cross);
        Reset(FrequencyPlan.Default(0), 0, 63);
    }

    public event Action<int>? ChannelSelected;

    public bool ShowPeak
    {
        get => _showPeak;
        set { _showPeak = value; InvalidateVisual(); }
    }

    public void Reset(FrequencyPlan plan, int first, int last)
    {
        if (first is < 0 or > 63) throw new ArgumentOutOfRangeException(nameof(first));
        if (last < first || last > 63) throw new ArgumentOutOfRangeException(nameof(last));
        // Keep the plan that produced the trace, even after retuning either radio.
        (Plan, _first, _last) = (plan, first, last);
        Array.Fill(_live, Missing);
        Array.Fill(_peaks, Missing);
        _hover = _selected = null;
        _axisLabels.Clear();
        InvalidateVisual();
    }

    public bool Accepts(ScanSample sample) =>
        sample.Channel >= _first && sample.Channel <= _last && Plan.FrequencyHz(sample.Channel) == sample.FrequencyHz;

    public void Add(int channel, int liveDbm, int peakDbm)
    {
        if (channel < _first || channel > _last) return;
        if (_live[channel] == liveDbm && _peaks[channel] == peakDbm) return;
        _live[channel] = liveDbm;
        _peaks[channel] = peakDbm;
        InvalidateVisual();
    }

    private static Brush Solid(uint rgb) => new SolidColorBrush(Color.FromUInt32(0xFF000000 | rgb));

    private static Pen Stroke(Brush brush, double width, DashStyle? dash = null)
    {
        return new Pen(brush, width) { LineJoin = PenLineJoin.Round, DashStyle = dash };
    }

    private double X(int ch) => _plot.Left + _plot.Width *
        (_first == _last ? 0.5 : (ch - _first) / (double)(_last - _first));

    private double Y(int dbm) => _plot.Bottom - _plot.Height * (Math.Clamp(dbm, -130, -10) + 130) / 120.0;

    private string Frequency(int ch) => Capture.MHz(Plan.FrequencyHz(ch));

    private void Label(DrawingContext dc, string text, double x, double y, Brush color,
                       TextAlignment align = TextAlignment.Left, double size = 12)
    {
        if (color != Muted || !_axisLabels.TryGetValue(text, out var label))
        {
            label = new FormattedText(text, CultureInfo.InvariantCulture, FlowDirection.LeftToRight,
                LabelFont, size, color);
            if (color == Muted) _axisLabels.Add(text, label);
        }
        if (align == TextAlignment.Right) x -= label.Width;
        if (align == TextAlignment.Center) x -= label.Width / 2;
        dc.DrawText(label, new Point(x, y - label.Height / 2));
    }

    public override void Render(DrawingContext dc)
    {
        dc.DrawRectangle(Card, null, new Rect(Bounds.Size));
        if (Bounds.Width < 200 || Bounds.Height < 88)
        {
            _plot = default;
            return;
        }

        _plot = new Rect(70, 27, Bounds.Width - 113, Bounds.Height - 58);
        DrawAxes(dc);
        if (_selected is int selected)
            dc.DrawLine(SelectedLine, new Point(X(selected), _plot.Top), new Point(X(selected), _plot.Bottom));

        if (ShowPeak) DrawSeries(dc, _peaks, Held, null);
        DrawSeries(dc, _live, Trace, SignalFill);
        if (_hover is int ch) DrawCursor(dc, ch);
    }

    private void DrawAxes(DrawingContext dc)
    {
        Label(dc, "dBm", 6, 8, Muted, size: 11);
        bool fixedChannels = Plan.StepHz == 0 && _first != _last;
        Label(dc, fixedChannels ? "CH" : "MHz", 6, _plot.Bottom + 18, Muted, size: 11);
        int rows = _plot.Height switch { >= 156 => 6, >= 104 => 4, >= 78 => 3, >= 52 => 2, _ => 1 };
        for (int i = 0; i <= rows; i++)
        {
            int value = -130 + 120 * i / rows;
            double y = Y(value);
            dc.DrawLine(Grid, new Point(_plot.Left, y), new Point(_plot.Right, y));
            Label(dc, value.ToString(CultureInfo.InvariantCulture), _plot.Left - 10, y, Muted, TextAlignment.Right);
        }
        int columns = Math.Min(_last - _first, Math.Clamp((int)(_plot.Width / 100), 1, 10));
        for (int i = 0; i <= columns; i++)
        {
            int ch = _first + (int)Math.Round((_last - _first) * (double)i / Math.Max(1, columns));
            double x = X(ch);
            dc.DrawLine(Grid, new Point(x, _plot.Top), new Point(x, _plot.Bottom));
            string label = fixedChannels ? ch.ToString(CultureInfo.InvariantCulture) : Frequency(ch);
            Label(dc, label, x, _plot.Bottom + 18, Muted, TextAlignment.Center);
        }
    }

    private void DrawSeries(DrawingContext dc, int[] values, Pen pen, Brush? fill)
    {
        // Break the path at every missing sample. A standalone reading is a point.
        var path = new StreamGeometry();
        var shade = fill == null ? null : new StreamGeometry();
        using (var g = path.Open())
        using (var under = shade?.Open())
        {
            for (int ch = _first; ch <= _last; ch++)
            {
                if (values[ch] == Missing) continue;
                int start = ch;
                while (ch < _last && values[ch + 1] != Missing) ch++;
                if (start == ch)
                {
                    var point = new Point(X(ch), Y(values[ch]));
                    if (fill != null)
                        dc.DrawRectangle(fill, null, new Rect(point.X - 3, point.Y, 6, _plot.Bottom - point.Y));
                    dc.DrawEllipse(pen.Brush, null, point, 3, 3);
                    continue;
                }
                g.BeginFigure(new Point(X(start), Y(values[start])), false);
                under?.BeginFigure(new Point(X(start), _plot.Bottom), true);
                for (int j = start; j <= ch; j++)
                {
                    var point = new Point(X(j), Y(values[j]));
                    if (j != start) g.LineTo(point);
                    under?.LineTo(point);
                }
                g.EndFigure(false);
                under?.LineTo(new Point(X(ch), _plot.Bottom));
                under?.EndFigure(true);
            }
        }
        if (shade != null) dc.DrawGeometry(fill, null, shade);
        dc.DrawGeometry(null, pen, path);
    }

    private void DrawCursor(DrawingContext dc, int ch)
    {
        int live = _live[ch];
        double x = X(ch), y = live == Missing ? _plot.Top + _plot.Height / 2 : Y(live);
        dc.DrawLine(CursorLine, new Point(x, _plot.Top), new Point(x, _plot.Bottom));
        if (live != Missing)
        {
            dc.DrawLine(CursorLine, new Point(_plot.Left, y), new Point(_plot.Right, y));
            dc.DrawEllipse(Card, Trace, new Point(x, y), 4, 4);
        }
        const double width = 178;
        double height = ShowPeak ? 78 : 58;
        double left = Math.Clamp(x + 16 + width < Bounds.Width ? x + 16 : x - 16 - width, 4, Bounds.Width - width - 4);
        double top = Math.Clamp(y - height / 2, 4, Bounds.Height - height - 4);
        dc.DrawRectangle(Popup, Outline, new Rect(left, top, width, height), 7, 7);
        Label(dc, $"CH {ch}", left + 11, top + 16, Bright);
        Label(dc, $"{Frequency(ch)} MHz", left + width - 11, top + 16, Bright, TextAlignment.Right);
        Label(dc, "Live", left + 11, top + 39, Muted);
        Label(dc, Power(live), left + width - 11, top + 39, Signal, TextAlignment.Right);
        if (ShowPeak)
        {
            Label(dc, "Peak", left + 11, top + 59, Muted);
            Label(dc, Power(_peaks[ch]), left + width - 11, top + 59, Peak, TextAlignment.Right);
        }
        static string Power(int dbm) => dbm == Missing ? "—" : $"{dbm} dBm";
    }

    private int? HitChannel(Point p) => _plot.Width > 0 && _plot.Contains(p)
        ? _first + (int)Math.Round((p.X - _plot.Left) / _plot.Width * (_last - _first))
        : null;

    protected override void OnPointerMoved(PointerEventArgs e)
    {
        base.OnPointerMoved(e);
        var ch = HitChannel(e.GetPosition(this));
        if (ch == _hover) return;
        _hover = ch;
        InvalidateVisual();
    }

    protected override void OnPointerExited(PointerEventArgs e)
    {
        base.OnPointerExited(e);
        _hover = null;
        InvalidateVisual();
    }

    protected override void OnPointerPressed(PointerPressedEventArgs e)
    {
        base.OnPointerPressed(e);
        if (!e.GetCurrentPoint(this).Properties.IsLeftButtonPressed) return;
        if (HitChannel(e.GetPosition(this)) is not int ch) return;
        Focus();
        _selected = ch;
        e.Handled = true;
        InvalidateVisual();
        ChannelSelected?.Invoke(ch);
    }

    protected override void OnKeyDown(KeyEventArgs e)
    {
        base.OnKeyDown(e);
        int ch = _hover ?? _selected ?? _first;
        switch (e.Key)
        {
            case Key.Left: _hover = Math.Max(_first, ch - 1); break;
            case Key.Right: _hover = Math.Min(_last, ch + 1); break;
            case Key.Escape: _hover = _selected = null; break;
            case Key.Enter:
            case Key.Space:
                _selected = ch;
                ChannelSelected?.Invoke(ch);
                break;
            default: return;
        }
        InvalidateVisual();
        e.Handled = true;
    }
}
