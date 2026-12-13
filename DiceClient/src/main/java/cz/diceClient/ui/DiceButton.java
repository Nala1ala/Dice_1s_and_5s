package cz.diceClient.ui;

import javax.swing.*;
import java.awt.*;

/** Custom button rendering a six-sided die with pips, unrolled state, and lock highlight. */
public class DiceButton extends JButton {
    private int value = 0; // 0 = not rolled yet, 1..6 = rolled face value
    private boolean locked = false;

    public DiceButton(int index) {
        setPreferredSize(new Dimension(92, 108));
        setFocusPainted(false);
        setContentAreaFilled(false);
        setBorderPainted(false);
        setCursor(Cursor.getPredefinedCursor(Cursor.HAND_CURSOR));
        setToolTipText("Die #" + (index + 1));
    }

    public void updateDie(int value, boolean locked, boolean interactive) {
        this.value = value;
        this.locked = locked;
        setEnabled(interactive && value > 0);
        repaint();
    }

    @Override
    protected void paintComponent(Graphics g) {
        Graphics2D g2 = (Graphics2D) g.create();
        g2.setRenderingHint(RenderingHints.KEY_ANTIALIASING, RenderingHints.VALUE_ANTIALIAS_ON);

        int size = Math.min(getWidth() - 12, getHeight() - 26);
        int x = (getWidth() - size) / 2;
        int y = 6;

        // Background color based on rolled and locked state
        if (value <= 0) {
            g2.setColor(new Color(235, 238, 242));
        } else if (locked) {
            g2.setColor(new Color(255, 243, 205));
        } else {
            g2.setColor(Color.WHITE);
        }
        g2.fillRoundRect(x, y, size, size, 16, 16);

        // Border highlight when locked
        g2.setStroke(new BasicStroke(locked ? 3.0f : 1.5f));
        g2.setColor(locked ? new Color(217, 119, 6) : new Color(160, 170, 180));
        g2.drawRoundRect(x, y, size, size, 16, 16);

        if (value <= 0) {
            // Unrolled die indicator
            g2.setColor(new Color(120, 130, 140));
            g2.setFont(new Font("SansSerif", Font.BOLD, 28));
            FontMetrics fm = g2.getFontMetrics();
            String q = "?";
            g2.drawString(q, x + (size - fm.stringWidth(q)) / 2, y + (size + fm.getAscent()) / 2 - 4);
        } else {
            drawPips(g2, x, y, size, value);
        }

        // Status label below the die
        g2.setFont(new Font("SansSerif", Font.BOLD, 11));
        if (locked) {
            g2.setColor(new Color(180, 83, 9));
            drawCenteredText(g2, "LOCKED", getWidth() / 2, y + size + 15);
        } else if (value <= 0) {
            g2.setColor(new Color(120, 130, 140));
            drawCenteredText(g2, "NOT ROLLED", getWidth() / 2, y + size + 15);
        } else if (isEnabled()) {
            g2.setColor(new Color(75, 85, 99));
            drawCenteredText(g2, "CLICK TO LOCK", getWidth() / 2, y + size + 15);
        }

        g2.dispose();
    }

    private void drawPips(Graphics2D g2, int x, int y, int size, int val) {
        g2.setColor(locked ? new Color(180, 83, 9) : new Color(30, 41, 59));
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

    private void drawCenteredText(Graphics2D g2, String text, int centerX, int baselineY) {
        FontMetrics fm = g2.getFontMetrics();
        g2.drawString(text, centerX - fm.stringWidth(text) / 2, baselineY);
    }
}