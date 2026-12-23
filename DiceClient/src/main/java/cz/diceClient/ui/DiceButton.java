package cz.diceClient.ui;

import javax.swing.*;
import java.awt.*;

/**
 * Paints a die face and its current interaction state without relying on platform button styling.
 * A zero value represents a die that has not been rolled in the current turn.
 */
public class DiceButton extends JButton {
    private int value = 0;
    private boolean locked = false;
    private boolean busted = false;

    /**
     * Creates a die button with the fixed board size and human-readable die number.
     *
     * @param index zero-based die index used only for the tooltip
     */
    public DiceButton(int index) {
        setPreferredSize(new Dimension(92, 108));
        setFocusPainted(false);
        setContentAreaFilled(false);
        setBorderPainted(false);
        setToolTipText("Die #" + (index + 1));
    }

    /** Replaces the displayed die state and derives whether the user may select it. */
    public void updateDie(int value, boolean locked, boolean interactive, boolean busted) {
        this.value = value;
        this.locked = locked;
        this.busted = busted;
        setEnabled(interactive && value > 0 && !busted);
        setCursor(isEnabled()
                ? Cursor.getPredefinedCursor(Cursor.HAND_CURSOR)
                : Cursor.getDefaultCursor());
        repaint();
    }

    @Override
    protected void paintComponent(Graphics g) {
        Graphics2D g2 = (Graphics2D) g.create();
        g2.setRenderingHint(RenderingHints.KEY_ANTIALIASING, RenderingHints.VALUE_ANTIALIAS_ON);

        int size = Math.min(getWidth() - 12, getHeight() - 26);
        int x = (getWidth() - size) / 2;
        int y = 6;

        if (busted && value > 0) {
            g2.setColor(new Color(254, 226, 226));
        } else if (value <= 0) {
            g2.setColor(new Color(235, 238, 242));
        } else if (locked) {
            g2.setColor(new Color(255, 243, 205));
        } else {
            g2.setColor(Color.WHITE);
        }
        g2.fillRoundRect(x, y, size, size, 16, 16);

        g2.setStroke(new BasicStroke((locked || busted) ? 3.0f : 1.5f));
        if (busted && value > 0) {
            g2.setColor(new Color(220, 38, 38));
        } else if (locked) {
            g2.setColor(new Color(217, 119, 6));
        } else {
            g2.setColor(new Color(160, 170, 180));
        }
        g2.drawRoundRect(x, y, size, size, 16, 16);

        if (value <= 0) {
            g2.setColor(new Color(120, 130, 140));
            g2.setFont(new Font("SansSerif", Font.BOLD, 28));
            FontMetrics fm = g2.getFontMetrics();
            String q = "?";
            g2.drawString(q, x + (size - fm.stringWidth(q)) / 2, y + (size + fm.getAscent()) / 2 - 4);
        } else {
            drawPips(g2, x, y, size, value);
        }

        g2.setFont(new Font("SansSerif", Font.BOLD, 11));
        if (busted && value > 0) {
            g2.setColor(new Color(185, 28, 28));
            drawCenteredText(g2, "BUST", getWidth() / 2, y + size + 15);
        } else if (locked) {
            g2.setColor(new Color(180, 83, 9));
            drawCenteredText(g2, "LOCKED", getWidth() / 2, y + size + 15);
        } else if (value <= 0) {
            g2.setColor(new Color(120, 130, 140));
            drawCenteredText(g2, "NOT ROLLED", getWidth() / 2, y + size + 15);
        } else if (isEnabled()) {
            g2.setColor(new Color(37, 99, 235));
            drawCenteredText(g2, "CLICK TO LOCK", getWidth() / 2, y + size + 15);
        }

        g2.dispose();
    }

    /** Places the standard pip pattern for faces one through six within the die bounds. */
    private void drawPips(Graphics2D g2, int x, int y, int size, int val) {
        if (busted) {
            g2.setColor(new Color(185, 28, 28));
        } else if (locked) {
            g2.setColor(new Color(180, 83, 9));
        } else {
            g2.setColor(new Color(30, 41, 59));
        }

        int pipDiameter = size / 5;
        int offset = pipDiameter / 2;

        int left = x + size / 4;
        int center = x + size / 2;
        int right = x + (3 * size) / 4;

        int top = y + size / 4;
        int middle = y + size / 2;
        int bottom = y + (3 * size) / 4;

        if (val % 2 == 1) {
            g2.fillOval(center - offset, middle - offset, pipDiameter, pipDiameter);
        }
        if (val >= 2) {
            g2.fillOval(left - offset, top - offset, pipDiameter, pipDiameter);
            g2.fillOval(right - offset, bottom - offset, pipDiameter, pipDiameter);
        }
        if (val >= 4) {
            g2.fillOval(right - offset, top - offset, pipDiameter, pipDiameter);
            g2.fillOval(left - offset, bottom - offset, pipDiameter, pipDiameter);
        }
        if (val == 6) {
            g2.fillOval(left - offset, middle - offset, pipDiameter, pipDiameter);
            g2.fillOval(right - offset, middle - offset, pipDiameter, pipDiameter);
        }
    }

    /** Centers a label by its measured pixel width rather than character count. */
    private void drawCenteredText(Graphics2D g2, String text, int centerX, int baselineY) {
        FontMetrics fm = g2.getFontMetrics();
        g2.drawString(text, centerX - fm.stringWidth(text) / 2, baselineY);
    }
}
